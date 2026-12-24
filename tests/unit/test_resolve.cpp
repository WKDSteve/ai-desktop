// A resolver that hangs holds no request to a model on another machine: every client asks for the address with a limit
// first and reports it. No test here reaches the network.

#include <chrono>
#include <future>
#include <string>

#include "anthropic_client.hpp"
#include "catalog.hpp"
#include "gemini_client.hpp"
#include "minitest.hpp"
#include "openai_client.hpp"
#include "resolve.hpp"

namespace resolve = ai_desktop::resolve;

namespace {

constexpr int kLimitMs = 50;

// The resolver answers only when this goes; the lookups it still holds end then.
class HangingResolver {
public:
    HangingResolver() {
        resolve::use_lookup([released = release_.get_future().share()](const std::string&) {
            released.wait();
            return true;
        });
    }
    ~HangingResolver() {
        resolve::use_lookup({});
        release_.set_value();
    }

private:
    std::promise<void> release_;
};

struct ScopedEnv {
    ScopedEnv(const char* variable, const std::string& value) : name(variable) { minitest::set_env(name, value); }
    ~ScopedEnv() { minitest::set_env(name, ""); }
    const char* name;
};

bool names_the_wait(const std::string& error, const std::string& label, const std::string& host) {
    return error == label + ": no answer yet to the question for the address of " + host;
}

}  // namespace

TEST(resolve_says_what_is_wrong_and_names_only_the_host) {
    resolve::use_lookup([](const std::string& name) { return name == "there.example"; });
    CHECK(resolve::failure("https://there.example", "box", kLimitMs * 100).empty());
    CHECK(resolve::failure("https://gone.example:8443", "box", kLimitMs * 100) == "box: no address found for gone.example");
    const std::string unreadable = resolve::failure("https://user:secret@there.example", "box", kLimitMs * 100);
    CHECK(!unreadable.empty());
    CHECK(unreadable.find("secret") == std::string::npos);
    resolve::use_lookup({});
}

TEST(resolve_does_not_ask_for_this_machine) {
    HangingResolver hanging;
    for (const char* origin : {"http://127.0.0.1:1234", "http://localhost:1234", "http://[::1]:1234"}) {
        CHECK(resolve::failure(origin, "local", kLimitMs).empty());
    }
}

TEST(resolve_a_custom_model_ends_with_a_message_when_the_resolver_hangs) {
    HangingResolver hanging;
    ai_desktop::openai::Endpoint endpoint;
    endpoint.base_url = "http://box1.example:8080";
    endpoint.label = "my-model";
    endpoint.key_required = false;
    const auto answer = ai_desktop::openai::ask("hi", "", "m", kLimitMs, endpoint);
    CHECK(!answer.ok);
    CHECK(names_the_wait(answer.error_message, "my-model", "box1.example"));
    const std::string streamed =
        ai_desktop::openai::ask_stream("hi", "", "m", kLimitMs, endpoint, [](const std::string&) {});
    CHECK(names_the_wait(streamed, "my-model", "box1.example"));
    const auto picture = ai_desktop::openai::generate_image("hi", "m", 1024, kLimitMs, endpoint);
    CHECK(!picture.ok);
    CHECK(names_the_wait(picture.error, "my-model", "box1.example"));
}

TEST(resolve_the_cloud_providers_end_with_a_message_when_the_resolver_hangs) {
    HangingResolver hanging;
    ScopedEnv anthropic_key("ANTHROPIC_API_KEY", "test-key");
    ScopedEnv gemini_key("GEMINI_API_KEY", "test-key");
    const auto drop = [](const std::string&) {};
    CHECK(names_the_wait(ai_desktop::anthropic::ask("hi", "", "m", kLimitMs).error_message, "anthropic",
                         "api.anthropic.com"));
    CHECK(names_the_wait(ai_desktop::anthropic::ask_stream("hi", "", "m", kLimitMs, drop), "anthropic",
                         "api.anthropic.com"));
    CHECK(names_the_wait(ai_desktop::gemini::ask("hi", "", "gemini-m", kLimitMs).error_message, "gemini",
                         "generativelanguage.googleapis.com"));
    CHECK(names_the_wait(ai_desktop::gemini::ask_stream("hi", "", "gemini-m", kLimitMs, drop), "gemini",
                         "generativelanguage.googleapis.com"));
}

TEST(resolve_the_model_list_names_the_provider_whose_address_is_not_there) {
    resolve::use_lookup([](const std::string&) { return false; });
    ScopedEnv ollama_host("AI_DESKTOP_OLLAMA_HOST", "http://box1.example:11434");
    ScopedEnv anthropic_key("ANTHROPIC_API_KEY", "test-key");
    const std::string listed = ai_desktop::catalog::list(true).dump();
    CHECK(listed.find("anthropic: no address found for api.anthropic.com") != std::string::npos);
    resolve::use_lookup({});
}
