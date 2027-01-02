// The door-only login of a mobile device: ES256 verification, one-time challenges, short-lived tokens. See the header
// for why this never touches the management-API login in session.hpp.

#include "mobile_auth.hpp"

#include <algorithm>
#include <array>
#include <cstdint>

#include <openssl/bn.h>
#include <openssl/ec.h>
#include <openssl/ecdsa.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <openssl/x509.h>

#include "nlohmann/json.hpp"

namespace ai_desktop::mobile_auth {

namespace {

constexpr char kSep = '\x1f';  // never in a device id (a-z0-9-), a base64url string or a tier name

std::string random_bytes(std::size_t n) {
    std::string out(n, '\0');
    if (RAND_bytes(reinterpret_cast<unsigned char*>(out.data()), static_cast<int>(n)) != 1) return "";
    return out;
}

std::string sha256_hex(const std::string& bytes) {
    unsigned char md[EVP_MAX_MD_SIZE];
    unsigned int len = 0;
    if (EVP_Digest(bytes.data(), bytes.size(), md, &len, EVP_sha256(), nullptr) != 1) return "";
    static const char* const hex = "0123456789abcdef";
    std::string out;
    out.reserve(len * 2);
    for (unsigned int i = 0; i < len; ++i) {
        out.push_back(hex[md[i] >> 4]);
        out.push_back(hex[md[i] & 0x0f]);
    }
    return out;
}

// ECDSA P-256 + SHA-256 over `message`, signature as DER. Caller has already turned a raw r||s into DER.
bool verify_der(EVP_PKEY* pkey, const std::string& message, const unsigned char* der, std::size_t der_len) {
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    if (!ctx) return false;
    bool ok = EVP_DigestVerifyInit(ctx, nullptr, EVP_sha256(), nullptr, pkey) == 1 &&
              EVP_DigestVerify(ctx, der, der_len, reinterpret_cast<const unsigned char*>(message.data()),
                               message.size()) == 1;
    EVP_MD_CTX_free(ctx);
    return ok;
}

// Turn the raw r||s of WebCrypto (64 bytes for P-256) into a DER ECDSA-Sig-Value. Returns a freshly allocated buffer in
// `der`/`der_len` (OPENSSL_free on success); false on any error.
bool raw_to_der(const std::string& raw, unsigned char*& der, int& der_len) {
    if (raw.size() != 64) return false;
    ECDSA_SIG* sig = ECDSA_SIG_new();
    if (!sig) return false;
    BIGNUM* r = BN_bin2bn(reinterpret_cast<const unsigned char*>(raw.data()), 32, nullptr);
    BIGNUM* s = BN_bin2bn(reinterpret_cast<const unsigned char*>(raw.data()) + 32, 32, nullptr);
    bool ok = r && s && ECDSA_SIG_set0(sig, r, s) == 1;  // set0 takes over r and s on success
    if (!ok) {
        BN_free(r);
        BN_free(s);
        ECDSA_SIG_free(sig);
        return false;
    }
    der = nullptr;
    der_len = i2d_ECDSA_SIG(sig, &der);
    ECDSA_SIG_free(sig);
    return der_len > 0;
}

}  // namespace

bool b64url_decode(const std::string& in, std::string& out) {
    static std::array<int, 256> table = [] {
        std::array<int, 256> t{};
        t.fill(-1);
        const char* const a = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
        for (int i = 0; i < 64; ++i) t[static_cast<unsigned char>(a[i])] = i;
        return t;
    }();
    out.clear();
    std::uint32_t acc = 0;
    int bits = 0;
    for (char c : in) {
        if (c == '=') return false;  // base64url carries no padding
        const int v = table[static_cast<unsigned char>(c)];
        if (v < 0) return false;
        acc = (acc << 6) | static_cast<std::uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<char>((acc >> bits) & 0xff));
        }
    }
    // Leftover bits must be zero padding of at most 5 bits; more means a truncated byte.
    if (bits >= 6) return false;
    if (bits > 0 && (acc & ((1u << bits) - 1)) != 0) return false;
    return true;
}

std::string b64url_encode(const std::string& bytes) {
    static const char* const a = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string out;
    std::uint32_t acc = 0;
    int bits = 0;
    for (unsigned char c : bytes) {
        acc = (acc << 8) | c;
        bits += 8;
        while (bits >= 6) {
            bits -= 6;
            out.push_back(a[(acc >> bits) & 0x3f]);
        }
    }
    if (bits > 0) out.push_back(a[(acc << (6 - bits)) & 0x3f]);
    return out;
}

bool verify_es256(const std::string& pubkey_spki_b64url, const std::string& message, const std::string& signature) {
    std::string spki;
    if (!b64url_decode(pubkey_spki_b64url, spki) || spki.empty()) return false;
    const unsigned char* p = reinterpret_cast<const unsigned char*>(spki.data());
    EVP_PKEY* pkey = d2i_PUBKEY(nullptr, &p, static_cast<long>(spki.size()));
    if (!pkey) return false;
    // Only an EC key of 256 bits: the raw-signature path assumes 32-byte r and s.
    if (EVP_PKEY_base_id(pkey) != EVP_PKEY_EC || EVP_PKEY_bits(pkey) != 256) {
        EVP_PKEY_free(pkey);
        return false;
    }
    bool ok = false;
    if (signature.size() == 64) {
        unsigned char* der = nullptr;
        int der_len = 0;
        if (raw_to_der(signature, der, der_len)) {
            ok = verify_der(pkey, message, der, static_cast<std::size_t>(der_len));
            OPENSSL_free(der);
        }
    } else {
        ok = verify_der(pkey, message, reinterpret_cast<const unsigned char*>(signature.data()), signature.size());
    }
    EVP_PKEY_free(pkey);
    return ok;
}

std::string sha256_bytes(const std::string& bytes) {
    unsigned char md[EVP_MAX_MD_SIZE];
    unsigned int len = 0;
    if (EVP_Digest(bytes.data(), bytes.size(), md, &len, EVP_sha256(), nullptr) != 1) return "";
    return std::string(reinterpret_cast<char*>(md), len);
}

Assertion verify_webauthn_assertion(const std::string& pubkey_spki_b64url, const std::string& expected_challenge_b64url,
                                    const std::string& expected_origin, const std::string& rp_id,
                                    const std::string& client_data_json, const std::string& authenticator_data,
                                    const std::string& signature) {
    Assertion out;
    // The client data: this must be a get() for our challenge at our origin.
    const auto client = nlohmann::json::parse(client_data_json, nullptr, false);
    if (!client.is_object()) {
        out.why = "clientDataJSON is not an object";
        return out;
    }
    if (client.value("type", std::string()) != "webauthn.get") {
        out.why = "clientDataJSON type is not webauthn.get";
        return out;
    }
    if (client.value("challenge", std::string()) != expected_challenge_b64url) {
        out.why = "the assertion is for another challenge";
        return out;
    }
    if (client.value("origin", std::string()) != expected_origin) {
        out.why = "the assertion is for another origin";
        return out;
    }
    // The authenticator data: our rpId, a real presence and a real user verification, and the signature counter.
    if (authenticator_data.size() < 37) {
        out.why = "authenticatorData is too short";
        return out;
    }
    if (authenticator_data.compare(0, 32, sha256_bytes(rp_id)) != 0) {
        out.why = "the assertion is for another rpId";
        return out;
    }
    const unsigned char flags = static_cast<unsigned char>(authenticator_data[32]);
    if ((flags & 0x01) == 0) {  // UP
        out.why = "the user was not present";
        return out;
    }
    if ((flags & 0x04) == 0) {  // UV -- a real presence/biometry check, not a silent signature (MOB-03)
        out.why = "the user was not verified (no biometry/lock)";
        return out;
    }
    out.sign_count = (static_cast<std::uint64_t>(static_cast<unsigned char>(authenticator_data[33])) << 24) |
                     (static_cast<std::uint64_t>(static_cast<unsigned char>(authenticator_data[34])) << 16) |
                     (static_cast<std::uint64_t>(static_cast<unsigned char>(authenticator_data[35])) << 8) |
                     static_cast<std::uint64_t>(static_cast<unsigned char>(authenticator_data[36]));
    // The signature is over authenticatorData || SHA-256(clientDataJSON), with the passkey's public key (ES256, DER sig).
    const std::string message = authenticator_data + sha256_bytes(client_data_json);
    if (!verify_es256(pubkey_spki_b64url, message, signature)) {
        out.why = "the assertion signature does not verify";
        return out;
    }
    out.ok = true;
    return out;
}

namespace {
std::string challenge_key(const std::string& device, Purpose purpose, const std::string& scope, const std::string& challenge) {
    std::string k = device;
    k.push_back(kSep);
    k.push_back(purpose == Purpose::Login ? 'L' : 'A');
    k.push_back(kSep);
    k += scope;
    k.push_back(kSep);
    k += challenge;
    return k;
}
}  // namespace

std::string Store::issue_challenge(const std::string& device, Purpose purpose, const std::string& scope) {
    const std::string bytes = random_bytes(32);
    if (bytes.empty()) return "";
    const std::string b64 = b64url_encode(bytes);
    const auto now = Clock::now();
    std::lock_guard<std::mutex> lock(mutex_);
    // Prune expired first, then cap: the oldest open challenge goes if we are at the limit.
    for (auto it = challenges_.begin(); it != challenges_.end();) {
        it = (now - it->second.at > kChallengeLifetime) ? challenges_.erase(it) : std::next(it);
    }
    if (challenges_.size() >= kMaxChallenges) {
        auto oldest = std::min_element(challenges_.begin(), challenges_.end(),
                                       [](const auto& a, const auto& b) { return a.second.at < b.second.at; });
        if (oldest != challenges_.end()) challenges_.erase(oldest);
    }
    challenges_[challenge_key(device, purpose, scope, b64)] = {bytes, purpose, scope, now};
    return b64;
}

bool Store::take_challenge(const std::string& device, Purpose purpose, const std::string& scope, const std::string& challenge,
                           std::string& message) {
    const auto now = Clock::now();
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = challenges_.find(challenge_key(device, purpose, scope, challenge));
    if (it == challenges_.end()) return false;
    const Challenge c = it->second;
    challenges_.erase(it);  // one-time, whether or not the signature later verifies
    if (now - c.at > kChallengeLifetime) return false;
    message = c.bytes;
    return true;
}

std::string Store::issue_token(const std::string& device, const std::string& tier) {
    const std::string raw = random_bytes(32);
    if (raw.empty()) return "";
    static const char* const hex = "0123456789abcdef";
    std::string token;
    token.reserve(64);
    for (unsigned char c : raw) {
        token.push_back(hex[c >> 4]);
        token.push_back(hex[c & 0x0f]);
    }
    const auto now = Clock::now();
    std::lock_guard<std::mutex> lock(mutex_);
    // One token per device, and prune expired; cap by dropping the oldest.
    for (auto it = tokens_.begin(); it != tokens_.end();) {
        it = (it->second.device == device || now - it->second.at > kTokenLifetime) ? tokens_.erase(it) : std::next(it);
    }
    if (tokens_.size() >= kMaxTokens) {
        auto oldest = std::min_element(tokens_.begin(), tokens_.end(),
                                       [](const auto& a, const auto& b) { return a.second.at < b.second.at; });
        if (oldest != tokens_.end()) tokens_.erase(oldest);
    }
    tokens_[sha256_hex(token)] = {device, tier, now};
    return token;
}

bool Store::token_holder(const std::string& authorization, std::string& device, std::string& tier) {
    static const std::string kPrefix = "Bearer ";
    if (authorization.size() != kPrefix.size() + 64 || authorization.compare(0, kPrefix.size(), kPrefix) != 0) return false;
    // The token is hex of 256 random bits; the map is keyed by its digest, so the lookup leaks nothing about it.
    const std::string key = sha256_hex(authorization.substr(kPrefix.size()));
    const auto now = Clock::now();
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = tokens_.find(key);
    if (it == tokens_.end()) return false;
    if (now - it->second.at > kTokenLifetime) {
        tokens_.erase(it);
        return false;
    }
    it->second.at = now;  // a use keeps it alive
    device = it->second.device;
    tier = it->second.tier;
    return true;
}

void Store::forget_device(const std::string& device) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto it = tokens_.begin(); it != tokens_.end();) {
        it = it->second.device == device ? tokens_.erase(it) : std::next(it);
    }
    for (auto it = challenges_.begin(); it != challenges_.end();) {
        it = it->first.rfind(device + kSep, 0) == 0 ? challenges_.erase(it) : std::next(it);
    }
}

std::string Store::issue_pairing(const std::string& id, const std::string& name, const std::string& tier) {
    const std::string bytes = random_bytes(16);  // 128-bit, MOB-04
    if (bytes.empty()) return "";
    const std::string code = b64url_encode(bytes);
    const auto now = Clock::now();
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto it = pairings_.begin(); it != pairings_.end();) {
        it = (now - it->second.at > kPairingLifetime) ? pairings_.erase(it) : std::next(it);
    }
    if (pairings_.size() >= kMaxPairings) {
        auto oldest = std::min_element(pairings_.begin(), pairings_.end(),
                                       [](const auto& a, const auto& b) { return a.second.at < b.second.at; });
        if (oldest != pairings_.end()) pairings_.erase(oldest);
    }
    pairings_[sha256_hex(code)] = {id, name, tier, now};
    return code;
}

bool Store::take_pairing(const std::string& code, std::string& id, std::string& name, std::string& tier) {
    const auto now = Clock::now();
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = pairings_.find(sha256_hex(code));
    if (it == pairings_.end()) return false;
    const Pairing p = it->second;
    pairings_.erase(it);  // one-time
    if (now - p.at > kPairingLifetime) return false;
    id = p.id;
    name = p.name;
    tier = p.tier;
    return true;
}

void Store::reset_for_tests() {
    std::lock_guard<std::mutex> lock(mutex_);
    challenges_.clear();
    tokens_.clear();
    pairings_.clear();
}

}  // namespace ai_desktop::mobile_auth
