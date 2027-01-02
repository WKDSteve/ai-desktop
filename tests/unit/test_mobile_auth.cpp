// The door-only login of a mobile device (src/mobile_auth.*): ES256 verification against a WebCrypto-style public key,
// one-time challenges bound to a purpose and scope, and short-lived tokens. MTST-01: the crypto and the lifecycle are
// pinned here before any route uses them.

#include "mobile_auth.hpp"

#include <openssl/bn.h>
#include <openssl/ecdsa.h>
#include <openssl/evp.h>
#include <openssl/x509.h>  // i2d_PUBKEY

#include <memory>
#include <string>

#include "minitest.hpp"

using namespace ai_desktop;

namespace {

// A P-256 key for the test, standing in for the device's non-exportable WebCrypto key.
struct Key {
    EVP_PKEY* pkey = nullptr;
    ~Key() { EVP_PKEY_free(pkey); }
};

EVP_PKEY* gen_p256() { return EVP_EC_gen("P-256"); }

// SPKI DER, base64url -- what crypto.subtle.exportKey("spki", publicKey) yields.
std::string spki_b64url(EVP_PKEY* pkey) {
    unsigned char* der = nullptr;
    const int len = i2d_PUBKEY(pkey, &der);
    std::string out(reinterpret_cast<char*>(der), len > 0 ? static_cast<std::size_t>(len) : 0);
    OPENSSL_free(der);
    return mobile_auth::b64url_encode(out);
}

// A DER ES256 signature of `message`.
std::string sign_der(EVP_PKEY* pkey, const std::string& message) {
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    EVP_DigestSignInit(ctx, nullptr, EVP_sha256(), nullptr, pkey);
    std::size_t len = 0;
    EVP_DigestSign(ctx, nullptr, &len, reinterpret_cast<const unsigned char*>(message.data()), message.size());
    std::string sig(len, '\0');
    EVP_DigestSign(ctx, reinterpret_cast<unsigned char*>(sig.data()), &len,
                   reinterpret_cast<const unsigned char*>(message.data()), message.size());
    sig.resize(len);
    EVP_MD_CTX_free(ctx);
    return sig;
}

// The raw r||s (64 bytes) WebCrypto produces, from a DER signature.
std::string der_to_raw(const std::string& der) {
    const unsigned char* p = reinterpret_cast<const unsigned char*>(der.data());
    ECDSA_SIG* sig = d2i_ECDSA_SIG(nullptr, &p, static_cast<long>(der.size()));
    const BIGNUM* r = nullptr;
    const BIGNUM* s = nullptr;
    ECDSA_SIG_get0(sig, &r, &s);
    std::string raw(64, '\0');
    BN_bn2binpad(r, reinterpret_cast<unsigned char*>(raw.data()), 32);
    BN_bn2binpad(s, reinterpret_cast<unsigned char*>(raw.data()) + 32, 32);
    ECDSA_SIG_free(sig);
    return raw;
}

}  // namespace

TEST(mobile_auth_b64url_roundtrip) {
    for (const std::string& s : {std::string(""), std::string("A"), std::string("hello"), std::string("\x00\x01\xff\xfe", 4)}) {
        std::string back;
        CHECK(mobile_auth::b64url_decode(mobile_auth::b64url_encode(s), back));
        CHECK_EQ(back, s);
    }
    std::string out;
    CHECK(!mobile_auth::b64url_decode("AA=", out));   // no padding in base64url
    CHECK(!mobile_auth::b64url_decode("a/b+c", out));  // not the base64url alphabet
}

TEST(mobile_auth_verify_es256_der_and_raw) {
    Key k;
    k.pkey = gen_p256();
    CHECK(k.pkey != nullptr);
    const std::string pub = spki_b64url(k.pkey);
    const std::string msg = "a challenge of 32 random bytes..";
    const std::string der = sign_der(k.pkey, msg);
    CHECK(mobile_auth::verify_es256(pub, msg, der));                 // DER signature
    CHECK(mobile_auth::verify_es256(pub, msg, der_to_raw(der)));     // raw r||s, as WebCrypto gives it
}

TEST(mobile_auth_verify_es256_rejects_tamper_and_wrong_key) {
    Key k, other;
    k.pkey = gen_p256();
    other.pkey = gen_p256();
    const std::string pub = spki_b64url(k.pkey);
    const std::string msg = "the real message here............";
    const std::string raw = der_to_raw(sign_der(k.pkey, msg));
    CHECK(mobile_auth::verify_es256(pub, msg, raw));
    CHECK(!mobile_auth::verify_es256(pub, "a different message.............", raw));  // wrong message
    CHECK(!mobile_auth::verify_es256(spki_b64url(other.pkey), msg, raw));             // wrong key
    std::string bad = raw;
    bad[0] ^= 0x01;
    CHECK(!mobile_auth::verify_es256(pub, msg, bad));                                  // tampered signature
    CHECK(!mobile_auth::verify_es256("not base64url!!", msg, raw));                    // junk key
    CHECK(!mobile_auth::verify_es256(pub, msg, "short"));                              // not 64 bytes, not DER
}

TEST(mobile_auth_challenge_is_one_time_and_scoped) {
    mobile_auth::Store store;
    const std::string c = store.issue_challenge("phone", mobile_auth::Purpose::Login, "");
    CHECK(!c.empty());
    std::string msg;
    // Wrong purpose or scope does not match the open challenge.
    CHECK(!store.take_challenge("phone", mobile_auth::Purpose::Approve, "", c, msg));
    CHECK(!store.take_challenge("phone", mobile_auth::Purpose::Login, "other", c, msg));
    CHECK(!store.take_challenge("other", mobile_auth::Purpose::Login, "", c, msg));
    // The right device/purpose/scope consumes it once.
    CHECK(store.take_challenge("phone", mobile_auth::Purpose::Login, "", c, msg));
    CHECK_EQ(msg.size(), static_cast<std::size_t>(32));
    CHECK(!store.take_challenge("phone", mobile_auth::Purpose::Login, "", c, msg));  // gone after one use
}

TEST(mobile_auth_approve_challenge_bound_to_request) {
    mobile_auth::Store store;
    const std::string c = store.issue_challenge("phone", mobile_auth::Purpose::Approve, "worker\n7");
    std::string msg;
    CHECK(!store.take_challenge("phone", mobile_auth::Purpose::Approve, "worker\n8", c, msg));   // other term
    CHECK(!store.take_challenge("phone", mobile_auth::Purpose::Approve, "other\n7", c, msg));    // other request
    CHECK(store.take_challenge("phone", mobile_auth::Purpose::Approve, "worker\n7", c, msg));    // the bound one
}

namespace {
// SHA-256 as raw bytes, to build an authenticatorData and to hash clientDataJSON in the test.
std::string sha(const std::string& s) { return mobile_auth::sha256_bytes(s); }

// A minimal authenticatorData: rpIdHash(32) + flags(1) + signCount(4, big-endian). No extensions.
std::string auth_data(const std::string& rp_id, unsigned char flags, std::uint32_t count) {
    std::string a = sha(rp_id);
    a.push_back(static_cast<char>(flags));
    a.push_back(static_cast<char>((count >> 24) & 0xff));
    a.push_back(static_cast<char>((count >> 16) & 0xff));
    a.push_back(static_cast<char>((count >> 8) & 0xff));
    a.push_back(static_cast<char>(count & 0xff));
    return a;
}
}  // namespace

TEST(mobile_auth_webauthn_assertion) {
    Key k;
    k.pkey = gen_p256();
    const std::string pub = spki_b64url(k.pkey);
    const std::string challenge = mobile_auth::b64url_encode("a 32-byte approval challenge....");
    const std::string origin = "https://pc.example-net.ts.net:8444";
    const std::string rp = "pc.example-net.ts.net";
    const std::string client =
        std::string("{\"type\":\"webauthn.get\",\"challenge\":\"") + challenge + "\",\"origin\":\"" + origin + "\"}";
    const unsigned char UP_UV = 0x01 | 0x04;
    const std::string ad = auth_data(rp, UP_UV, 7);
    const std::string sig = sign_der(k.pkey, ad + sha(client));  // signature is over authData || SHA-256(clientData)

    const auto ok = mobile_auth::verify_webauthn_assertion(pub, challenge, origin, rp, client, ad, sig);
    CHECK(ok.ok);
    CHECK_EQ(ok.sign_count, static_cast<std::uint64_t>(7));

    // Each guard, one at a time.
    CHECK(!mobile_auth::verify_webauthn_assertion(pub, "another-challenge", origin, rp, client, ad, sig).ok);  // bound challenge
    CHECK(!mobile_auth::verify_webauthn_assertion(pub, challenge, "https://evil.example", rp, client, ad, sig).ok);  // origin
    CHECK(!mobile_auth::verify_webauthn_assertion(pub, challenge, origin, "evil.example", client, ad, sig).ok);  // rpId
    const std::string no_uv = auth_data(rp, 0x01, 7);  // present but not user-verified
    const std::string sig_no_uv = sign_der(k.pkey, no_uv + sha(client));
    CHECK(!mobile_auth::verify_webauthn_assertion(pub, challenge, origin, rp, client, no_uv, sig_no_uv).ok);  // UV required
    std::string bad_sig = sig;
    bad_sig[10] ^= 0x01;
    CHECK(!mobile_auth::verify_webauthn_assertion(pub, challenge, origin, rp, client, ad, bad_sig).ok);  // signature
}

TEST(mobile_auth_token_lifecycle) {
    mobile_auth::Store store;
    const std::string t = store.issue_token("phone", "approve");
    CHECK_EQ(t.size(), static_cast<std::size_t>(64));
    std::string device, tier;
    CHECK(store.token_holder("Bearer " + t, device, tier));
    CHECK_EQ(device, std::string("phone"));
    CHECK_EQ(tier, std::string("approve"));
    CHECK(!store.token_holder("Bearer " + std::string(64, '0'), device, tier));  // unknown
    CHECK(!store.token_holder(t, device, tier));                                  // no "Bearer " prefix
    // A new token for the same device drops the old one (one per device).
    const std::string t2 = store.issue_token("phone", "read");
    CHECK(!store.token_holder("Bearer " + t, device, tier));
    CHECK(store.token_holder("Bearer " + t2, device, tier));
    // Revoke ends the session at once.
    store.forget_device("phone");
    CHECK(!store.token_holder("Bearer " + t2, device, tier));
}
