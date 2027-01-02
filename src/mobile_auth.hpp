// The door-only login of a mobile device (ai mobil): challenge/signature with a non-exportable WebCrypto key, and a
// short-lived token that is accepted ONLY on the three mobile routes of the door -- never by the management API.
//
// Why this is its own module, not part of session.hpp: session.hpp is the login of the management API (the control
// secret and the dashboard session, the general keys of the machine). A mobile device must reach neither. So its proof
// is a third, door-restricted path that lives here; nothing in this file is ever consulted by session::token_matches or
// session::needs_proof. The rules this serves: MOB-03 (tiers per device, device confirmation to act), MOB-04 (one
// device, one key, revocable), PWA-03/MSEC-01 (the device holds a non-exportable key, no bearer secret), MTST-01.
//
// The device holds an ECDSA P-256 private key as a non-exportable WebCrypto CryptoKey; the hub keeps only the public
// key (SPKI, base64url). Login: the hub hands a random challenge, the device signs it (ES256), the hub verifies against
// the stored public key and hands back a token that lives a short while in memory. A privileged action (freigeben) is
// not this token alone: it also needs a fresh signature over a challenge bound to exactly the waiting request it acts
// on (MOB-03, MUI-01), so a stolen token cannot release a job on its own.

#pragma once

#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>

namespace ai_desktop::mobile_auth {

// How long a challenge waits for its signature, and how long a door token lives without use. Short: a mobile tunnel
// reconnects often, so the device signs in again rather than holding a long-lived credential (MSEC-01).
constexpr std::chrono::seconds kChallengeLifetime{120};
constexpr std::chrono::seconds kTokenLifetime{15 * 60};
// A pairing code (MOB-04) is shown to the person as a QR and typed/scanned by the new device right away, so it lives
// only a minute and is used once.
constexpr std::chrono::seconds kPairingLifetime{60};
constexpr std::size_t kMaxChallenges = 256;
constexpr std::size_t kMaxTokens = 64;
constexpr std::size_t kMaxPairings = 64;

// Verify an ES256 (ECDSA P-256 + SHA-256) signature of `message` against `pubkey_spki_b64url`, the device's public key
// as WebCrypto exports it (SubjectPublicKeyInfo DER, base64url). `signature` is the raw r||s of WebCrypto (64 bytes,
// IEEE P1363) or DER. False on any parse error, wrong curve, wrong length or bad signature -- never throws. Constant
// time is not a concern here: a public key and a signature are not secrets.
bool verify_es256(const std::string& pubkey_spki_b64url, const std::string& message, const std::string& signature);

// base64url (no padding) decode/encode, for the pubkey, the challenge and the signature as they cross the wire.
bool b64url_decode(const std::string& in, std::string& out);
std::string b64url_encode(const std::string& bytes);

// The raw SHA-256 (32 bytes) of `bytes`. For the rpIdHash and the clientDataJSON hash of a WebAuthn assertion.
std::string sha256_bytes(const std::string& bytes);

// The outcome of verifying a WebAuthn assertion (navigator.credentials.get). `ok` with the authenticator's signature
// counter, or `why` saying what failed. Never throws.
struct Assertion {
    bool ok = false;
    std::string why;
    std::uint64_t sign_count = 0;
};

// Verify a WebAuthn assertion for an approval (MOB-03, AND-05): the signature of the passkey over
// authenticatorData || SHA-256(clientDataJSON), plus the checks that make it this approval and no other --
//   * clientDataJSON: type == "webauthn.get", challenge == `expected_challenge_b64url`, origin == `expected_origin`;
//   * authenticatorData: rpIdHash == SHA-256(`rp_id`), the user-present and user-verified flags both set (real
//     presence/biometry, not a silent signature);
// and returns the signature counter so the caller can reject a replay or a cloned authenticator (non-monotonic). The
// caller has already bound the challenge to the one waiting request ({by, term}). `pubkey_spki_b64url` is the passkey's
// public key; `signature` is the assertion signature (DER, as WebAuthn gives it). Inputs that cross the wire as
// base64url (clientDataJSON, authenticatorData, signature) are passed here already decoded to raw bytes.
Assertion verify_webauthn_assertion(const std::string& pubkey_spki_b64url, const std::string& expected_challenge_b64url,
                                    const std::string& expected_origin, const std::string& rp_id,
                                    const std::string& client_data_json, const std::string& authenticator_data,
                                    const std::string& signature);

// A purpose keeps a challenge for one use only: a login challenge cannot stand in for an approve challenge, and an
// approve challenge is bound to the one waiting request it may release.
enum class Purpose { Login, Approve };

// The challenges a device has open, and the tokens it holds. One instance lives in the hub layer (in memory only;
// nothing here is written to disk). Every method takes the lock itself.
class Store {
public:
    using Clock = std::chrono::steady_clock;

    // A fresh random challenge (32 bytes, base64url) for `device` and `purpose`, bound to `scope` (for Approve the
    // "<by>\n<term>" of the waiting request; "" for Login). Returns "" when the system gives no random bytes. The
    // oldest challenge is dropped once kMaxChallenges stand open.
    std::string issue_challenge(const std::string& device, Purpose purpose, const std::string& scope);

    // Consume the challenge of `device`/`purpose`/`scope` whose base64url is `challenge`: true and the raw bytes in
    // `message` when it is open and not expired; it is used up whether or not the caller's signature later verifies
    // (a challenge is one-time). False for an unknown, expired or mismatched challenge.
    bool take_challenge(const std::string& device, Purpose purpose, const std::string& scope, const std::string& challenge,
                        std::string& message);

    // A new door token for `device` at tier `tier`; the old token of that device, if any, is dropped (one per device).
    std::string issue_token(const std::string& device, const std::string& tier);

    // The device and tier behind a token ("Bearer <hex>"), or false for an unknown or expired one. Compared in constant
    // time. A use refreshes the token's life.
    bool token_holder(const std::string& authorization, std::string& device, std::string& tier);

    // Drop every token and challenge of a device: on revoke, on a tier change, or when the device is removed. So a
    // revoke at the dashboard ends the device's session at once (MSEC-12, MOB-04).
    void forget_device(const std::string& device);

    // Open a pairing (MOB-04): the person names the new device's id, display name and tier; the hub hands back a
    // 128-bit one-time code (base64url) to show as a QR. Returns "" when the system gives no random bytes. The oldest
    // pairing is dropped once kMaxPairings stand open.
    std::string issue_pairing(const std::string& id, const std::string& name, const std::string& tier);

    // Redeem a pairing code: true and the device's id/name/tier when the code is open and not expired; it is used up on
    // the first redemption (one-time). False for an unknown, expired or spent code -- the caller answers all three the
    // same, so the code is no enumeration oracle.
    bool take_pairing(const std::string& code, std::string& id, std::string& name, std::string& tier);

    // Tests only.
    void reset_for_tests();

private:
    struct Challenge {
        std::string bytes;  // the raw challenge
        Purpose purpose;
        std::string scope;
        Clock::time_point at;
    };
    struct Token {
        std::string device;
        std::string tier;
        Clock::time_point at;
    };
    struct Pairing {
        std::string id;
        std::string name;
        std::string tier;
        Clock::time_point at;
    };
    std::mutex mutex_;
    // by device id -> its one open challenge per (purpose,scope) keyed by the base64url of the challenge
    std::unordered_map<std::string, Challenge> challenges_;  // key: device "\0" purpose "\0" scope "\0" challenge
    std::unordered_map<std::string, Token> tokens_;          // key: sha256_hex(token)
    std::unordered_map<std::string, Pairing> pairings_;      // key: sha256_hex(code), so the raw code is not kept
};

}  // namespace ai_desktop::mobile_auth
