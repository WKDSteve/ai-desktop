// The guard of an image run that goes to OpenAI: what the person did between the start of the run and the moment its
// text would go out. The routes cannot be held in between, so the run is called here as they call it.

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <thread>

#include "config.hpp"
#include "httplib.h"
#include "jobs.hpp"
#include "jobs_api.hpp"
#include "minitest.hpp"

namespace jobs = ai_desktop::jobs;
namespace jobs_api = ai_desktop::jobs_api;

namespace {

// Stands in for the Images API, which it refuses to answer with a picture: only that it was asked counts.
class Images {
public:
    Images() : dir_(minitest::make_temp_dir("image-run")) {
        // Not the settings of the person who runs the tests.
        minitest::set_env("AI_DESKTOP_CONFIG_DIR", dir_.u8string());
        ai_desktop::config::reload();
        server_.Post(".*", [this](const httplib::Request&, httplib::Response& res) {
            ++asked_;
            res.status = 500;
        });
        const int port = server_.bind_to_any_port("127.0.0.1");
        thread_ = std::thread([this] { server_.listen_after_bind(); });
        server_.wait_until_ready();
        minitest::set_env("AI_DESKTOP_OPENAI_BASE_URL", "http://127.0.0.1:" + std::to_string(port));
        minitest::set_env("AI_DESKTOP_IMAGE_BACKEND", "openai");
        minitest::set_env("OPENAI_API_KEY", "test-key-not-real");
    }
    ~Images() {
        server_.stop();
        thread_.join();
        for (const char* name : {"AI_DESKTOP_OPENAI_BASE_URL", "AI_DESKTOP_IMAGE_BACKEND", "OPENAI_API_KEY", "AI_DESKTOP_PRIVATE_AREAS",
                                 "AI_DESKTOP_CONFIG_DIR"}) {
            minitest::set_env(name, "");
        }
        jobs::store().clear();
        ai_desktop::config::reload();
        minitest::remove_tree(dir_);
    }
    int asked() const { return asked_; }

private:
    const std::filesystem::path dir_;
    httplib::Server server_;
    std::thread thread_;
    std::atomic<int> asked_{0};
};

// Starts a run, lets `meanwhile` happen and runs it. Returns why the run failed ("" when the job is gone).
std::string run_after(const std::function<void(const std::string&)>& meanwhile, bool confirmed = false) {
    minitest::set_env("AI_DESKTOP_PRIVATE_AREAS", "");
    jobs::Request request;
    request.source = "tasks-desktop";
    request.task_id = "demo/picture";
    request.title = "Picture";
    request.markdown = "a red star";
    request.area = "demo";
    request.kind = "image";
    const std::string id = jobs::store().add(request, false);
    std::uint64_t run = 0;
    CHECK(jobs::store().start(id, "gpt-image-1", std::nullopt, &run, confirmed).ok());
    meanwhile(id);
    jobs_api::run_job(std::make_shared<jobs_api::Hooks>(), id, run);
    const auto job = jobs::store().get(id);
    return job ? job->error : "";
}

}  // namespace

TEST(image_run_sends_nothing_once_the_job_was_stopped_deleted_or_its_area_became_private) {
    Images images;
    const auto make_private = [](const std::string&) { minitest::set_env("AI_DESKTOP_PRIVATE_AREAS", "demo"); };
    run_after([](const std::string& id) { CHECK(jobs::store().cancel(id).ok()); });
    CHECK_EQ(images.asked(), 0);
    run_after([](const std::string& id) { CHECK(jobs::store().remove(id)); });
    CHECK_EQ(images.asked(), 0);
    CHECK_EQ(run_after(make_private), std::string("the job is private and gpt-image-1 is not local: nothing was sent"));
    CHECK_EQ(images.asked(), 0);
    // Without any of it the same run does go out, and so does one the person said yes to.
    run_after([](const std::string&) {});
    CHECK_EQ(images.asked(), 1);
    run_after(make_private, true);
    CHECK_EQ(images.asked(), 2);
}
