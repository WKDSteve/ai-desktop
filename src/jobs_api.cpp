// The HTTP routes of the jobs (hand over, list, run, cancel, delete) and the threads that run them.

#include "jobs_api.hpp"

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

#include "agent.hpp"
#include "api.hpp"
#include "ci_status.hpp"
#include "config.hpp"
#include "control_secret.hpp"
#include "draft.hpp"
#include "image.hpp"
#include "jobs.hpp"
#include "legacy.hpp"
#include "model_choice.hpp"
#include "model_rule.hpp"
#include "models.hpp"
#include "ollama_client.hpp"
#include "openai_client.hpp"
#include "process.hpp"
#include "path_xp.hpp"
#include "questions.hpp"
#include "review.hpp"
#include "session.hpp"
#include "summary.hpp"
#include "usage.hpp"
#include "worktree.hpp"

using json = nlohmann::json;

namespace ai_desktop::jobs_api {

namespace {

using HooksPtr = std::shared_ptr<const Hooks>;

// Ids are 16 hex digits (jobs::new_id); the routes take nothing else.
constexpr const char* kIdPattern = "([0-9a-f]{16})";

// AI_DESKTOP_JOBS_PER_MINUTE (1-1000) replaces the default of jobs::kRateLimit; read once.
std::size_t rate_limit() {
    const char* text = legacy::env("AI_DESKTOP_JOBS_PER_MINUTE");
    if (!text) {
        return jobs::kRateLimit;
    }
    char* end = nullptr;
    const long value = std::strtol(text, &end, 10);
    if (*end != '\0' || value < 1 || value > 1000) {
        std::cerr << "ai-desktop: AI_DESKTOP_JOBS_PER_MINUTE must be 1-1000; using " << jobs::kRateLimit << "\n";
        return jobs::kRateLimit;
    }
    return static_cast<std::size_t>(value);
}

jobs::RateLimiter& post_limiter() {
    static jobs::RateLimiter limiter(rate_limit(), jobs::kRateWindow);
    return limiter;
}

// Every route of the jobs: the Host must be this server's (DNS rebinding: a page of a foreign name that resolves to
// 127.0.0.1 is same-origin to the browser and sends no Origin on a GET).
bool own_host(const httplib::Request& req, httplib::Response& res, int port) {
    if (!is_own_host(req.get_header_value("Host"), port)) {
        api::send_error(res, 403, "unknown host");
        return false;
    }
    return true;
}

const std::string& secret_of(const Hooks& hooks) {
    static const std::string none;
    return hooks.secret ? *hooks.secret : none;
}

// The routes that change a job: the dashboard with its session token or a program with the control secret (the
// pre-routing handler of main.cpp asks the same; this holds should a route be registered without it). An Origin
// proves nothing: any program can send the dashboard's. So the confirmation of a private area cannot be given blind.
bool dashboard_or_secret(const httplib::Request& req, httplib::Response& res, const Hooks& hooks) {
    const std::string authorization = req.get_header_value("Authorization");
    if (control_secret::matches(authorization, secret_of(hooks)) || session::token_matches(authorization)) {
        return true;
    }
    api::send_error(res, 401, "a session of the dashboard or the control secret of ai-desktop is required");
    return false;
}

// The model of a job that names none: jobs_model (claude-code unless set), else default_model. An image job draws
// with the backend of the setting image_backend: the first model of OpenAI's Images API, else default_model (an SVG).
std::string model_or_default(const std::string& model, const std::string& kind) {
    if (!model.empty()) {
        return model;
    }
    if (kind == image::kKind) {
        return config::effective("image_backend") == image::kBackendOpenAI ? image::kOpenAIModels[0]
                                                                           : ollama::default_model();
    }
    const std::string jobs_model = config::effective("jobs_model");
    return jobs_model.empty() ? ollama::default_model() : jobs_model;
}

// The way to stop a run (the process tree of an agent, the connection to a model), by job id; registered while it lasts.
std::mutex g_cancel_mutex;
struct Cancel {
    std::uint64_t run;
    std::function<void()> stop;
};
std::map<std::string, Cancel> g_cancels;

void cancel_run(const std::string& id) {
    // Under the lock: the run thread takes the entry away (under it) before it lets go of the child.
    std::lock_guard<std::mutex> lock(g_cancel_mutex);
    const auto it = g_cancels.find(id);
    if (it != g_cancels.end()) {
        it->second.stop();
    }
}

// Is this run still the job's current one, and running?
bool still_running(const std::string& id, std::uint64_t run) {
    const auto job = jobs::store().get(id);
    return job && job->status == jobs::Status::Running && job->run == run;
}

// Names the way to stop a run while it lasts. Takes the entry away on every way out (an exception too): a stop must
// never reach a child or a client that is gone. Only this run's entry: a run started since (after a cancel) has its own.
class StopEntry {
public:
    StopEntry(const std::string& id, std::uint64_t run, std::function<void()> stop) : id_(id), run_(run) {
        std::lock_guard<std::mutex> lock(g_cancel_mutex);
        g_cancels[id_] = Cancel{run_, std::move(stop)};
    }
    void remove() {
        if (removed_) return;
        removed_ = true;
        std::lock_guard<std::mutex> lock(g_cancel_mutex);
        if (const auto it = g_cancels.find(id_); it != g_cancels.end() && it->second.run == run_) {
            g_cancels.erase(it);
        }
    }
    ~StopEntry() { remove(); }
    StopEntry(const StopEntry&) = delete;
    StopEntry& operator=(const StopEntry&) = delete;

private:
    const std::string id_;
    const std::uint64_t run_;
    bool removed_ = false;
};

// Does the job count as private now? A draft is made before its area is chosen: the strictest class holds (a local
// model, or the person's yes).
bool private_now(const jobs::Request& request) {
    return request.kind == draft::kKind || jobs::is_private(request.area, request.private_hint);
}

// Whether a run with `model` is known to stay on this machine, by the settings and the Ollama of now. run_image sends
// an image model of OpenAI to OpenAI whatever models::resolve says, so such a model is never local here: neither a
// custom model of that id nor AI_DESKTOP_PREFIXES_OPENAI may skip the question. The same holds for claude-code, which
// runs Claude Code whatever AI_DESKTOP_PREFIXES_CLAUDE says.
bool stays_here(const std::string& model) {
    return !image::is_openai_model(model) && !agent::is_agent_model(model) &&
           models::resolve(model, models::Look::now).local;
}

// Why a model is not one that stays here, after its name.
std::string not_local(const std::string& model) {
    const bool sent_away = image::is_openai_model(model) || agent::is_agent_model(model);
    return sent_away ? " is not local" : models::not_local(models::resolve(model));
}

// Why the text of this run may not go to `model`, or "": asked right before it goes out, wherever it goes. Reading
// diffs or a brief takes a while; by now the person may have deleted or stopped the job, its area may be private (every
// area is while the settings cannot be read), or the model may be on another machine. Only the person's yes lasts.
std::string must_not_send(const std::string& id, std::uint64_t run, const std::string& model) {
    const auto job = jobs::store().get(id);
    if (!job || job->status != jobs::Status::Running || job->run != run) {
        return "the job was deleted or stopped: nothing was sent";
    }
    if (!job->confirmed && !jobs::may_send(private_now(job->request), stays_here(model))) {
        return "the job is private and " + model + not_local(model) + ": nothing was sent";
    }
    return "";
}

// The claim name of the agent of a job (the brief's examples and the prompt use it).
std::string by_of(const std::string& id) {
    return "ai-desktop:" + id;
}

std::string one_line(const std::string& text) {
    std::string line = text.substr(0, text.find_first_of("\r\n"));
    return line.size() > 300 ? line.substr(0, 300) : line;
}

// Runs Claude Code headless as `spec` says; returns "" or the error. The output streams into the job.
std::string run_claude(const HooksPtr& hooks, const std::string& id, std::uint64_t run, process::Spec spec,
                       const std::string& model) {
    if (std::string why = must_not_send(id, run, model); !why.empty()) {
        return why;
    }
    for (auto& removal : agent::session_env_removals(process::env_names())) {
        spec.env.push_back(std::move(removal));
    }
    const auto started = std::chrono::steady_clock::now();
    std::string error;
    auto child = process::start(spec, &error);
    if (!child) {
        return "Claude Code did not start: " + error;
    }
    // Declared after the child, so it goes first.
    StopEntry entry(id, run, [raw = child.get()] { raw->kill(); });
    // Cancelled while the brief or the diffs were fetched, or the child started: it ends at once.
    if (!still_running(id, run)) {
        child->kill();
    }
    bool got_result = false;
    std::string result_error;
    long input_tokens = 0;
    long output_tokens = 0;
    child->read_lines(
        [&](const std::string& line) {
            const agent::Event event = agent::render(line);
            if (!event.text.empty() && !jobs::store().append(id, run, event.text)) {
                // Cancelled or put away: nothing more is shown; the process tree is ended by the cancel.
            }
            if (event.final) {
                got_result = true;
                input_tokens = event.input_tokens;
                output_tokens = event.output_tokens;
                if (event.is_error) {
                    result_error = event.error.empty() ? "Claude Code reported an error" : "Claude Code: " + event.error;
                }
            }
        },
        1024 * 1024);
    const int code = child->wait();
    const std::string stderr_text = child->stderr_tail();
    entry.remove();
    child.reset();

    const bool ok = got_result && result_error.empty() && code == 0;
    if (hooks->usage) {
        hooks->usage(agent::kModel, model, ok, input_tokens, output_tokens,
                     std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started)
                         .count());
    }
    if (!result_error.empty()) {
        return result_error;
    }
    if (!got_result) {
        return "Claude Code ended without a result (exit code " + std::to_string(code) + ")" +
               (stderr_text.empty() ? "" : ": " + one_line(jobs::sanitize(stderr_text)));
    }
    if (code != 0) {
        return "Claude Code ended with exit code " + std::to_string(code);
    }
    return "";
}

// The folder of the runs' git worktrees (src/worktree.hpp), beside the config.
std::filesystem::path worktree_root() {
    return std::filesystem::u8path(config::directory()) / "job-worktrees";
}

// The git worktree of a hand-over in a repository (src/worktree.hpp): made before the brief (which reads the checks
// of the worktree), removed on every way out of run_job() (an exception too), after the agent's process tree.
class RunWorktree {
public:
    RunWorktree(const std::string& id, std::uint64_t run) : id_(id), run_(run) {}
    RunWorktree(const RunWorktree&) = delete;
    RunWorktree& operator=(const RunWorktree&) = delete;
    ~RunWorktree() { remove_now(); }
    // Removes it now (once): before the job is finished, so the line of the removal still reaches its output.
    void remove_now() {
        if (!own_ || removed_) {
            return;
        }
        removed_ = true;
        try {
            const worktree::Removal removal = worktree::remove(worktree_root(), *own_);
            if (removal.done) {
                jobs::store().append(id_, run_, worktree::describe(*own_, removal));
            }
        } catch (...) {
            // Never out of a destructor: the record stays, the end of ai-desktop or its next start removes it.
        }
    }
    // Makes the worktree of `repo`; "" or why there is none.
    std::string make(const std::filesystem::path& repo) {
        worktree::Worktree made;
        std::string note;
        std::string why;
        if (!worktree::create(worktree_root(), repo, worktree::name_of(id_, run_), made, &note, &why)) {
            return why;
        }
        own_ = std::move(made);
        jobs::store().append(id_, run_, "▸ worktree " + own_->dir.u8string() + " (branch " + own_->branch + ")\n");
        if (!note.empty()) {
            jobs::store().append(id_, run_, "▸ " + note + "\n");
        }
        return "";
    }
    const std::optional<worktree::Worktree>& get() const { return own_; }

private:
    std::string id_;
    std::uint64_t run_;
    std::optional<worktree::Worktree> own_;
    bool removed_ = false;
};

// A hand-over on Claude Code: the brief of the tasks family appended to its system prompt (from a file in the
// person's config folder, not a shared temp folder where another user could plant a link), the tasks command first
// on its PATH, the vault in TASKS_VAULT. With a repository of the area the agent works in `own`, a git worktree of
// its own made from origin/main, never in the shared checkout `cwd`.
std::string run_agent(const HooksPtr& hooks, const std::string& id, std::uint64_t run, const jobs::Request& request,
                      const std::filesystem::path& claude, const agent::TasksCommand& tasks,
                      const agent::Brief& brief, const std::filesystem::path& cwd,
                      const std::optional<worktree::Worktree>& own, const std::string& model) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path dir = fs::u8path(config::directory()) / "job-briefs";
    fs::create_directories(dir, ec);
    // One file per run: a run cancelled before removes its own file at its end, never the one of a run started since.
    const fs::path brief_file = dir / (id + "-" + std::to_string(run) + ".brief.md");
    {
        std::ofstream out(brief_file, std::ios::binary | std::ios::trunc);
        out << brief.markdown;
        if (!out) {
            return "cannot write the brief to " + brief_file.u8string();
        }
    }
#ifdef _WIN32
    const char separator = ';';
#else
    const char separator = ':';
#endif
    const char* path = std::getenv("PATH");
    process::Spec spec;
    spec.program = claude;
    spec.args = agent::claude_args(brief_file, fs::u8path(request.vault), agent::submodel(model));
    spec.cwd = own ? own->dir : cwd;
    spec.env = {{"PATH", tasks.bin_dir.u8string() + separator + (path ? path : "")},
                {"TASKS_VAULT", request.vault}};
    spec.stdin_text = agent::prompt(request, by_of(id), own ? own->branch : "");
    const std::string error = run_claude(hooks, id, run, std::move(spec), model);
    fs::remove(brief_file, ec);
    return error;
}

// One answer of a model, streamed into the job.
std::string run_once(const HooksPtr& hooks, const std::string& id, std::uint64_t run, const std::string& prompt,
                     const std::string& system, const std::string& model) {
    if (std::string why = must_not_send(id, run, model); !why.empty()) {
        return why;
    }
    Stop stop;
    const StopEntry entry(id, run, [stop]() mutable { stop.stop(); });
    // Cancelled since the check above, before the entry was there: nothing is sent.
    if (!still_running(id, run)) {
        stop.stop();
    }
    return hooks->run(
        prompt, system, model, [&id, run](const std::string& delta) { jobs::store().append(id, run, delta); }, stop);
}

// The model that answers when Claude Code cannot: default_model, or what the general rule about models makes of it. A yes
// of the person to a model the rule speaks against was for that one, not for this.
model_choice::Choice stand_in() {
    return model_choice::for_run(model_rule::current().rule, ollama::default_model(), false, false);
}

// Without Claude Code (or what it needs) a job is answered once by default_model, and says why; a private job whose
// fallback model is not local sends nothing.
void answer_once_instead(const HooksPtr& hooks, const std::string& id, std::uint64_t run, const jobs::Job& job,
                         const std::string& why, const std::string& prompt, const std::string& system) {
    const model_choice::Choice choice = stand_in();
    if (!choice.ok()) {
        jobs::store().finish(id, run, why + "; " + choice.refusal);
        return;
    }
    const std::string& fallback = choice.model;
    jobs::store().describe(id, run, "model", why + "; one answer of " + fallback + " instead", nullptr);
    if (job.is_private && !stays_here(fallback)) {
        jobs::store().finish(id, run, "the area is private and " + fallback + not_local(fallback) + ": nothing was sent");
        return;
    }
    jobs::store().finish(id, run, run_once(hooks, id, run, prompt, system, fallback));
}

// A review (`review-done`, src/review.hpp): the diffs of the task's commits go into the prompt; Claude Code only reads
// (Read, Glob, Grep; shell, edits and the web refused), another model answers once. Nothing is written.
void run_review(const HooksPtr& hooks, const std::string& id, std::uint64_t run, const jobs::Job& job) {
    const jobs::Request& request = job.request;
    // review-done reads the commits that delivered the task, prepare-decision the ones its references name;
    // split-plan reads no commits, but the brief of the tasks family for the allowed values of its drafts.
    const bool decision = request.kind == review::kDecisionKind;
    const bool split = request.kind == review::kSplitKind;
    std::vector<review::Commit> commits;
    if (decision) {
        commits = review::refs_of(request.markdown, "refs");
    } else if (!split) {
        commits = review::commits_of(request.markdown);
    }
    std::string prompt;
    std::string system;
    std::string what;
    if (split) {
        agent::Brief brief;
        const bool have_brief = agent::fetch_brief(agent::find_tasks(), by_of(id), brief).ok();
        prompt = review::split_prompt(request, have_brief ? brief.markdown : "", id);
        system = review::split_system();
        what = "split";
    } else {
        const std::string diff_text = review::diffs(request.vault, commits);
        if (decision) {
            prompt = review::decision_prompt(request, diff_text, id);
        } else {
            // The CI of the commits, read by ai-desktop (the agent has no tool for it): the task's `ci:`, the kept
            // results of `testing ci commit --recall` and the hosted CI through `testing ci remote`. The answer of
            // --recall goes to a folder of this job in the person's config folder, not a shared temp folder.
            const std::filesystem::path scratch =
                std::filesystem::u8path(config::directory()) / "review-ci" / (id + "-" + std::to_string(run));
            const std::string ci = ci_status::section(request.vault, commits, ci_status::task_ci(request.markdown),
                                                      agent::find_testing(), scratch);
            std::error_code ignored;
            std::filesystem::remove_all(scratch, ignored);
            prompt = review::prompt(request, diff_text, id, ci);
        }
        system = decision ? review::decision_system() : review::system();
        what = decision ? "decision" : "review";
    }
    if (!still_running(id, run)) {
        return;  // cancelled while the diffs were read
    }
    if (!agent::is_agent_model(job.model)) {
        jobs::store().describe(id, run, "model", what + ": one answer, read only", nullptr);
        jobs::store().finish(id, run, run_once(hooks, id, run, prompt, system, job.model));
        return;
    }
    std::string why;
    const auto claude = agent::find_claude(&why);
    std::filesystem::path cwd;
    if (!claude.empty()) {
        cwd = agent::work_dir(request.vault, request.area, &why);
    }
    if (!why.empty()) {
        answer_once_instead(hooks, id, run, job, why, prompt, system);
        return;
    }
    jobs::store().describe(id, run, agent::kModel, what + ": read only (Read, Glob, Grep)", nullptr);
    process::Spec spec;
    spec.program = claude;
    spec.args =
        review::claude_args(review::read_dirs(request.vault, commits, request.area), agent::submodel(job.model));
    spec.cwd = cwd;
    spec.stdin_text = prompt;
    jobs::store().finish(id, run, run_claude(hooks, id, run, std::move(spec), job.model));
}

// What a kind that answers once brings: its prompt, its system text, the check of the block of its answer, and what the
// job says of itself.
struct OneAnswer {
    std::string name;
    std::string prompt;
    std::string system;
    draft::Result (*extract)(const std::string& output, const nlohmann::json& choices);
    std::string not_local;  // why a fallback that is not local gets nothing of a private job
};

// Whether a kind answers once and is checked by a block of its own (`one_answer`).
bool is_one_answer(const std::string& kind) {
    return kind == draft::kKind || kind == questions::kKind || kind == path_xp::kKind;
}

OneAnswer one_answer(const jobs::Request& request) {
    if (request.kind == questions::kKind) {
        return {"questions", questions::prompt(request), questions::system(), questions::extract,
                "the area " + request.area + " is private"};
    }
    if (request.kind == path_xp::kKind) {
        return {"XP and rewards", path_xp::prompt(request), path_xp::system(), path_xp::extract,
                "the area " + request.area + " is private"};
    }
    return {"draft", draft::prompt(request), draft::system(), draft::extract,
            "the area of a draft is not known yet"};
}

// A draft (`draft-task`, src/draft.hpp), the questions of a path (`path-questions`, src/questions.hpp) or its XP and
// rewards (`path-xp`, src/path_xp.hpp): one answer without tools, on Claude Code (every tool refused, in an empty
// folder of its own, so no CLAUDE.md of a project is read) or any other model. The block of the answer is checked
// against the schema and the job's choices and kept as `draft` (or `draft_error`); the run itself fails only when the
// model gave no answer.
void run_draft(const HooksPtr& hooks, const std::string& id, std::uint64_t run, const jobs::Job& job) {
    namespace fs = std::filesystem;
    const jobs::Request& request = job.request;
    const OneAnswer kind = one_answer(request);
    std::string model = job.model;
    std::string error;
    if (agent::is_agent_model(model)) {
        std::string why;
        const auto claude = agent::find_claude(&why);
        std::error_code ec;
        const fs::path cwd = fs::u8path(config::directory()) / "draft-work";
        if (why.empty()) {
            fs::create_directories(cwd, ec);
            if (ec) {
                why = "cannot make the folder " + cwd.u8string();
            }
        }
        if (why.empty()) {
            jobs::store().describe(id, run, agent::kModel, kind.name + ": one answer, no tools", nullptr);
            process::Spec spec;
            spec.program = claude;
            spec.args = draft::claude_args(agent::submodel(model), kind.system);
            spec.cwd = cwd;
            spec.stdin_text = kind.prompt;
            error = run_claude(hooks, id, run, std::move(spec), model);
        } else {
            const model_choice::Choice choice = stand_in();
            if (!choice.ok()) {
                jobs::store().finish(id, run, why + "; " + choice.refusal);
                return;
            }
            model = choice.model;
            jobs::store().describe(id, run, "model", why + "; one answer of " + model + " instead", nullptr);
            // The fallback of a private job must run locally (a draft always is one: its area is not known yet).
            if (private_now(request) && !stays_here(model)) {
                jobs::store().finish(id, run, kind.not_local + " and " + model + not_local(model) + ": nothing was sent");
                return;
            }
            error = run_once(hooks, id, run, kind.prompt, kind.system, model);
        }
    } else {
        jobs::store().describe(id, run, "model", kind.name + ": one answer", nullptr);
        error = run_once(hooks, id, run, kind.prompt, kind.system, model);
    }
    if (error.empty()) {
        if (const auto now = jobs::store().get(id)) {
            const draft::Result result = kind.extract(now->output, request.choices);
            jobs::store().set_draft(id, run, result.draft, result.error);
        }
    }
    jobs::store().finish(id, run, error);
}

// Keeps the picture of a run in its file and in the job; a run that is no longer current removes its file again.
void keep_image(const std::string& id, std::uint64_t run, const jobs::Job& job, const std::string& format,
                const std::string& bytes, int width, const std::string& backend, const std::string& model) {
    std::string path;
    if (const std::string error = image::write_file(id, run, format, bytes, path); !error.empty()) {
        jobs::store().set_image(id, run, nullptr, "", error);
        return;
    }
    const nlohmann::json meta = image::metadata(format, bytes, path, job.request.image, width, backend, model);
    if (!jobs::store().set_image(id, run, meta, path, "")) {
        image::remove_file(path);
    }
}

// An image (`image`, src/image.hpp). The model decides the backend: a model of OpenAI's Images API only when the
// setting image_backend is openai, else an SVG of a local model. Nothing is sent to a service outside this machine
// without that setting, whatever model the job names. The picture is kept as a file until the caller answers.
void run_image(const HooksPtr& hooks, const std::string& id, std::uint64_t run, const jobs::Job& job) {
    const jobs::Request& request = job.request;
    const std::string& model = job.model;
    // The dashboard may have changed the prompt since the job came: the bounds of POST /jobs once more.
    if (request.markdown.size() > image::kMaxPromptBytes ||
        request.markdown.find_first_not_of(" \t\r\n") == std::string::npos) {
        jobs::store().finish(id, run, "the prompt of an image is 1 to " + std::to_string(image::kMaxPromptBytes) +
                                          " bytes: nothing was sent");
        return;
    }
    if (image::is_openai_model(model)) {
        if (config::effective("image_backend") != image::kBackendOpenAI) {
            jobs::store().finish(id, run, "the setting image_backend is not openai, so the prompt goes to no service "
                                          "outside this machine: nothing was sent");
            return;
        }
        if (const std::string why = must_not_send(id, run, model); !why.empty()) {
            jobs::store().finish(id, run, why);
            return;
        }
        jobs::store().describe(id, run, "model", "image: OpenAI Images API, " + model + ", quality low", nullptr);
        const auto started = std::chrono::steady_clock::now();
        Stop stop;
        StopEntry entry(id, run, [stop]() mutable { stop.stop(); });
        if (!still_running(id, run)) {
            stop.stop();
        }
        const openai::ImageResult result =
            openai::generate_image(image::openai_prompt(request.markdown, request.image), model, image::kOpenAISize,
                                   180000, openai::images_endpoint(), &stop);
        entry.remove();
        const long duration_ms = static_cast<long>(
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count());
        if (hooks->usage) {
            hooks->usage("openai", model, result.ok, result.input_tokens, result.output_tokens, duration_ms);
        }
        if (!still_running(id, run)) {
            return;
        }
        if (!result.ok) {
            jobs::store().finish(id, run, result.error);
            return;
        }
        jobs::store().append(id, run,
                             "▸ PNG " + std::to_string(image::kOpenAISize) + "x" + std::to_string(image::kOpenAISize) +
                                 ", " + std::to_string(result.png.size()) + " bytes\n");
        keep_image(id, run, job, "png", result.png, image::kOpenAISize, image::kBackendOpenAI, model);
        jobs::store().finish(id, run, "");
        return;
    }
    if (!models::resolve(model, models::Look::now).local) {
        jobs::store().finish(id, run, "an image is drawn as SVG by a local model only, and " + model +
                                          not_local(model) + ": nothing was sent");
        return;
    }
    jobs::store().describe(id, run, "model", "image: SVG of " + model, nullptr);
    const std::string error =
        run_once(hooks, id, run, image::svg_prompt(request.markdown, request.image), image::svg_system(), model);
    if (!error.empty()) {
        jobs::store().finish(id, run, error);
        return;
    }
    const auto now = jobs::store().get(id);
    if (!now) {
        return;
    }
    const std::string svg = image::extract_svg(now->output);
    if (const std::string why = image::check_svg(svg); !why.empty()) {
        // The run answered: it is done, but without a picture, and says why (as a draft says draft_error).
        jobs::store().set_image(id, run, nullptr, "", why);
    } else {
        keep_image(id, run, job, "svg", svg, request.image.size, image::kBackendSvg, model);
    }
    jobs::store().finish(id, run, "");
}

// The run of a job that Store::start() moved to Running, on a thread of its own: a review, Claude Code for the agent
// model (when it, the tasks command and its brief are there), else one answer of the model.
void run_job(const HooksPtr& hooks, const std::string& id, std::uint64_t run) {
    const auto job = jobs::store().get(id);
    if (!job) {
        return;
    }
    const jobs::Request& request = job->request;
    const std::string model = job->model;
    if (request.kind == review::kKind || request.kind == review::kDecisionKind || request.kind == review::kSplitKind) {
        run_review(hooks, id, run, *job);
        return;
    }
    if (is_one_answer(request.kind)) {
        run_draft(hooks, id, run, *job);
        return;
    }
    if (request.kind == image::kKind) {
        run_image(hooks, id, run, *job);
        return;
    }
    if (!agent::is_agent_model(model)) {
        jobs::store().describe(id, run, "model", "", nullptr);
        jobs::store().finish(id, run, run_once(hooks, id, run, jobs::run_prompt(request), jobs::run_system(), model));
        return;
    }
    std::string why;
    const auto claude = agent::find_claude(&why);
    agent::TasksCommand tasks;
    agent::Brief brief;
    std::filesystem::path cwd;
    RunWorktree own(id, run);
    if (!claude.empty()) {
        tasks = agent::find_tasks();
        cwd = agent::work_dir(request.vault, request.area, &why);
        if (why.empty() && tasks.ok() && cwd != std::filesystem::u8path(request.vault)) {
            // A repository of the area: the worktree first, so the brief names the checks of the stand the agent
            // works on. Without one the agent does not run at all, never in the shared checkout.
            if (const std::string error = own.make(cwd); !error.empty()) {
                jobs::store().finish(id, run, "no worktree of its own for the agent, so it does not run: " + error);
                return;
            }
        }
        if (why.empty()) {
            const std::filesystem::path repo = own.get() ? own.get()->dir : std::filesystem::path();
            if (const auto st = agent::fetch_brief(tasks, by_of(id), brief, repo); !st.ok()) {
                why = st.message;
            }
        }
    }
    if (!still_running(id, run)) {
        return;  // cancelled while the worktree was made or the brief fetched
    }
    if (why.empty()) {
        nlohmann::json info = {{"brief_version", brief.brief_version},
                               {"contract_schema", brief.contract_schema},
                               {"engine_version", brief.engine_version}};
        if (!brief.checks_source.empty()) {
            info["checks"] = brief.checks_source;
        }
        jobs::store().describe(id, run, agent::kModel, brief.note, info);
        const std::string error = run_agent(hooks, id, run, request, claude, tasks, brief, cwd, own.get(), model);
        own.remove_now();
        if (error.empty()) {
            // The summary of the run, taken from its output, checked and kept in memory only (src/summary.hpp).
            if (const auto now = jobs::store().get(id)) {
                const summary::Result result = summary::extract(now->output, id, usage::now_iso8601().substr(0, 10));
                jobs::store().set_summary(id, run, result.summary, result.error);
            }
        }
        jobs::store().finish(id, run, error);
        return;
    }
    own.remove_now();
    answer_once_instead(hooks, id, run, *job, why, jobs::run_prompt(request), jobs::run_system());
}

void spawn_run(const HooksPtr& hooks, const std::string& id, std::uint64_t run) {
    hooks->event("job", "jobs", id);
    std::thread([hooks, id, run] {
        try {
            run_job(hooks, id, run);
        } catch (const std::exception& e) {
            jobs::store().finish(id, run, std::string("ai-desktop: ") + e.what());
        } catch (...) {
            jobs::store().finish(id, run, "ai-desktop: unknown internal error");
        }
        hooks->event("job", "jobs", id);
    }).detach();
}

// A job as the routes show it: one that waits is judged by the settings of now, not of when it came.
json shown(jobs::Job job, bool with_text) {
    if (job.status == jobs::Status::Prefilled || job.status == jobs::Status::NeedsConfirmation) {
        job.is_private = private_now(job.request);
    }
    return jobs::to_json(job, with_text);
}

// Without its settings ai-desktop does not know which areas are private, nor whether jobs are taken at all: none is
// taken or started, whatever the person confirms. Empty when they can be read.
std::string refused_by_settings() {
    if (config::trouble().state != config::Trouble::State::unreadable) {
        return "";
    }
    return "ai-desktop cannot read its settings (config.json) and does not know which areas are private, so it takes "
           "and starts no job until it can; is another program holding the file?";
}

// The model a run is asked for, and what the person said yes to.
struct Wanted {
    std::string model;             // "" = the one of the settings
    bool confirm_private = false;  // the text may go to the model the job was held for
    bool confirm_rule = false;     // this model, though the general rule about models speaks against it
};

// Runs a job if the general rule about models and the rule of private areas let it; else it waits for the person.
// Returns the status to answer with (0 = ok); `by_rule` is the refusal of the general rule, if it was that.
config::Status run_or_hold(const HooksPtr& hooks, const std::string& id, const Wanted& wanted,
                           const std::optional<std::string>& markdown, model_choice::Choice* by_rule = nullptr) {
    const auto job = jobs::store().get(id);
    if (!job) {
        return {404, "no such job"};
    }
    if (const std::string why = refused_by_settings(); !why.empty()) {
        return {503, why};
    }
    // A yes is one to the model the job was held for, which is the one the question named: it runs when the answer names
    // none, and for another one the person is asked anew.
    const bool held = job->status == jobs::Status::NeedsConfirmation;
    const std::string named = wanted.model.empty() && wanted.confirm_private && held ? job->model : wanted.model;
    std::string model = model_or_default(named, job->request.kind);
    // For a picture nothing stands in: a model that draws is not one of the others, so it is refused, never replaced.
    // The private areas are asked after the rule, with the model it chose.
    const bool picture = job->request.kind == image::kKind;
    const auto choice  = model_choice::for_run(model_rule::current().rule, model, picture || !named.empty(),
                                               wanted.confirm_rule);
    if (!choice.ok()) {
        if (by_rule) *by_rule = choice;
        return {409, choice.refusal};
    }
    model = choice.model;
    const bool confirmed = wanted.confirm_private && held && model == job->model;
    // Judged now: the settings may have changed (or come back) since the job was taken.
    const bool is_private = private_now(job->request);
    jobs::store().set_private(id, is_private);
    if (!confirmed && !jobs::may_send(is_private, stays_here(model))) {
        // hold() refuses a job that runs (also one started since the get() above); only a held job is announced.
        if (jobs::store().hold(id, model).ok()) {
            hooks->event("job", "jobs", id);
        }
        if (config::trouble().state == config::Trouble::State::reset) {
            return {409, "the settings of ai-desktop were not valid and were reset, so every job counts as private until "
                         "they are saved again in its dashboard: it goes to a local model only, or after you "
                         "confirmed it"};
        }
        return {409, "the area '" + job->request.area + "' is private: it goes to a local model only, or after you " +
                         "confirmed it; " + model + not_local(model)};
    }
    std::uint64_t run = 0;
    config::Status st = jobs::store().start(id, model, markdown, &run, confirmed);
    if (!st.ok()) {
        return st;
    }
    spawn_run(hooks, id, run);
    return {};
}

}  // namespace

bool is_own_host(const std::string& host, int port) {
    const std::string suffix = ":" + std::to_string(port);
    for (const char* name : {"127.0.0.1", "localhost", "[::1]"}) {
        if (host == std::string(name) + suffix) {
            return true;
        }
    }
    return false;
}

void register_routes(httplib::Server& server, Hooks plain_hooks) {
    const auto hooks = std::make_shared<const Hooks>(std::move(plain_hooks));

    // A family app hands over a task. The order of the checks: the place (Host), that no browser sent it, the form
    // and size, the rate, the secret, the setting, the fields.
    server.Post("/jobs", [hooks](const httplib::Request& req, httplib::Response& res) {
        if (!own_host(req, res, hooks->port)) {
            return;
        }
        // A browser names the page that sent a request (Origin, Sec-Fetch-*) and a page cannot take that away. A
        // family app is a program and sends neither: a job never comes from a web page, the dashboard included.
        if (!req.get_header_value("Origin").empty() || req.has_header("Sec-Fetch-Site") ||
            req.has_header("Sec-Fetch-Mode")) {
            api::send_error(res, 403, "jobs are not taken from a web page");
            return;
        }
        if (req.get_header_value("Content-Type").rfind("application/json", 0) != 0) {
            api::send_error(res, 415, "Content-Type must be application/json");
            return;
        }
        if (req.body.size() > jobs::kMaxBodyBytes) {
            api::send_error(res, 413, "a job must not exceed " + std::to_string(jobs::kMaxBodyBytes / 1024) + " KiB");
            return;
        }
        if (secret_of(*hooks).empty()) {
            api::send_error(res, 503, "no control secret in force: ai-desktop could not write it at start");
            return;
        }
        if (!control_secret::matches(req.get_header_value("Authorization"), secret_of(*hooks))) {
            api::send_error(res, 401, "the control secret of ai-desktop is required");
            return;
        }
        // Counted after the secret: a program without it cannot use up the jobs of the family apps (and cannot
        // guess 256 bits either way).
        if (!post_limiter().allow()) {
            res.set_header("Retry-After", std::to_string(post_limiter().retry_after()));
            api::send_error(res, 429, "too many jobs; try again later");
            return;
        }
        if (const std::string why = refused_by_settings(); !why.empty()) {
            api::send_error(res, 503, why);
            return;
        }
        if (config::effective("jobs") != "on") {
            api::send_error(res, 403, "jobs from other apps are turned off in the settings of ai-desktop");
            return;
        }
        const json body = json::parse(req.body, nullptr, false);
        jobs::Request request;
        if (const auto st = jobs::parse_request(body, request); !st.ok()) {
            api::send_error(res, st.http, st.message);
            return;
        }
        const bool is_draft = is_one_answer(request.kind);
        const bool is_private = private_now(request);
        const bool run = request.mode == jobs::Mode::Run;
        // A picture is answered to the app that asked, as a draft is.
        const bool to_caller = is_draft || request.kind == image::kKind;
        const Wanted wanted{request.model};
        const std::string id = jobs::store().add(std::move(request), is_private);
        json out = {{"job_id", id}, {"private", is_private}};
        if (run) {
            model_choice::Choice by_rule;
            const config::Status st = run_or_hold(hooks, id, wanted, std::nullopt, &by_rule);
            if (!st.ok()) {
                // Held for the person (private area) or not started (too many runs): the job stands in the
                // dashboard either way, so the hand-over itself succeeded.
                out["note"] = st.message;
                if (!by_rule.ok()) {
                    out["rule"] = model_choice::refusal_json(by_rule);
                    hooks->event("job", "jobs", id);  // it waits there: an open dashboard shows it
                }
            }
        } else {
            hooks->event("job", "jobs", id);
        }
        if (const auto job = jobs::store().get(id)) {
            out["status"] = jobs::status_name(job->status);
        }
        // A draft, questions or a picture are answered to the app that asked: the dashboard does not come to the
        // front for it.
        if (!to_caller) {
            hooks->show(id);
        }
        api::send_json(res, 201, out);
    });

    server.Get("/jobs", [hooks](const httplib::Request& req, httplib::Response& res) {
        if (!own_host(req, res, hooks->port)) {
            return;
        }
        json list = json::array();
        for (const auto& job : jobs::store().list()) {
            list.push_back(shown(job, false));
        }
        api::send_json(res, 200, {{"jobs", list}, {"enabled", config::effective("jobs") == "on"}});
    });

    // The branches ended runs left behind with commits that are on no remote (src/worktree.hpp): the list, and the
    // person's "discard". It names the last commit the person saw, so a branch that moved since is not deleted.
    server.Get("/jobs/branches", [hooks](const httplib::Request& req, httplib::Response& res) {
        if (!own_host(req, res, hooks->port) || !dashboard_or_secret(req, res, *hooks)) {
            return;
        }
        std::vector<std::string> problems;
        json list = json::array();
        for (const auto& entry : worktree::kept(worktree_root(), &problems)) {
            list.push_back({{"repo", entry.repo.u8string()},
                            {"name", entry.repo.filename().u8string()},
                            {"branch", entry.branch},
                            {"tip", entry.tip},
                            {"when", entry.when},
                            {"subject", entry.subject},
                            {"unpushed", entry.unpushed}});
        }
        res.set_header("Cache-Control", "no-store");
        api::send_json(res, 200, {{"branches", list}, {"problems", problems}});
    });

    server.Post("/jobs/branches/discard", [hooks](const httplib::Request& req, httplib::Response& res) {
        if (!own_host(req, res, hooks->port) || !dashboard_or_secret(req, res, *hooks)) {
            return;
        }
        const json body = json::parse(req.body, nullptr, false);
        for (const char* field : {"repo", "branch", "tip"}) {
            if (!body.is_object() || !body.contains(field) || !body[field].is_string()) {
                api::send_error(res, 400, "'repo', 'branch' and 'tip' must be strings");
                return;
            }
        }
        std::string error;
        switch (worktree::discard(worktree_root(), body["repo"].get<std::string>(), body["branch"].get<std::string>(),
                                  body["tip"].get<std::string>(), &error)) {
            case worktree::Discard::Done:
                res.status = 204;
                return;
            case worktree::Discard::NotKept:
                api::send_error(res, 404, "no such branch of an ended job");
                return;
            case worktree::Discard::Moved:
                api::send_error(res, 409, "the branch has another last commit now; look at it again");
                return;
            case worktree::Discard::Failed:
                api::send_error(res, 500, "git did not delete the branch: " + error);
                return;
        }
    });

    server.Get(std::string("/jobs/") + kIdPattern, [hooks](const httplib::Request& req, httplib::Response& res) {
        if (!own_host(req, res, hooks->port)) {
            return;
        }
        const auto job = jobs::store().get(req.matches[1].str());
        if (!job) {
            api::send_error(res, 404, "no such job");
            return;
        }
        api::send_json(res, 200, shown(*job, true));
    });

    // {model?, markdown?, confirm_private?, confirm_rule?}: the dashboard runs a job, with the text as the person left it.
    const std::string run_path = std::string("/jobs/") + kIdPattern + "/run";
    server.Post(run_path, [hooks](const httplib::Request& req, httplib::Response& res) {
        if (!own_host(req, res, hooks->port) || !dashboard_or_secret(req, res, *hooks)) {
            return;
        }
        if (req.body.size() > jobs::kMaxBodyBytes) {
            api::send_error(res, 413, "a job must not exceed " + std::to_string(jobs::kMaxBodyBytes / 1024) + " KiB");
            return;
        }
        json body = req.body.empty() ? json::object() : json::parse(req.body, nullptr, false);
        if (body.is_discarded() || !body.is_object()) {
            api::send_error(res, 400, "the request body must be a JSON object");
            return;
        }
        std::string model;
        if (body.contains("model") && !body["model"].is_null()) {
            if (!body["model"].is_string() || body["model"].get<std::string>().size() > jobs::kMaxModelBytes ||
                !jobs::text_error(body["model"].get<std::string>(), false).empty()) {
                api::send_error(res, 400, "'model' must be a model name of one line");
                return;
            }
            model = body["model"].get<std::string>();
        }
        std::optional<std::string> markdown;
        if (body.contains("markdown") && !body["markdown"].is_null()) {
            if (!body["markdown"].is_string()) {
                api::send_error(res, 400, "'markdown' must be a string");
                return;
            }
            markdown = body["markdown"].get<std::string>();
            if (markdown->size() > jobs::kMaxMarkdownBytes) {
                api::send_error(res, 400, "'markdown' is too long");
                return;
            }
            if (const std::string error = jobs::text_error(*markdown, true); !error.empty()) {
                api::send_error(res, 400, "'markdown': " + error);
                return;
            }
        }
        const auto yes = [&body](const char* field) { return body.contains(field) && body[field] == true; };
        const std::string id = req.matches[1].str();
        model_choice::Choice by_rule;
        const config::Status st =
            run_or_hold(hooks, id, {model, yes("confirm_private"), yes("confirm_rule")}, markdown, &by_rule);
        if (!st.ok()) {
            json error = {{"error", {{"message", st.message}}}};
            if (!by_rule.ok()) {
                error["rule"] = model_choice::refusal_json(by_rule);
            }
            if (const auto job = jobs::store().get(id)) {
                error["status"] = jobs::status_name(job->status);
                error["model"] = job->model;  // the one a yes starts
            }
            api::send_json(res, st.http, error);
            return;
        }
        const auto job = jobs::store().get(id);
        if (!job) {
            api::send_error(res, 404, "no such job");  // put away while it started
            return;
        }
        api::send_json(res, 200, shown(*job, true));
    });

    server.Delete(std::string("/jobs/") + kIdPattern, [hooks](const httplib::Request& req, httplib::Response& res) {
        if (!own_host(req, res, hooks->port) || !dashboard_or_secret(req, res, *hooks)) {
            return;
        }
        const std::string id = req.matches[1].str();
        // A running job is cancelled first, so its agent does not run on unseen.
        if (jobs::store().cancel(id).ok()) {
            cancel_run(id);
        }
        if (!jobs::store().remove(id)) {
            api::send_error(res, 404, "no such job");
            return;
        }
        res.status = 204;
    });

    // The picture of an image job while it waits for an answer: its bytes, for the caller to show as <img> (never as a
    // document: the headers forbid scripts, sniffing and caching).
    server.Get(std::string("/jobs/") + kIdPattern + "/image", [hooks](const httplib::Request& req,
                                                                      httplib::Response& res) {
        if (!own_host(req, res, hooks->port) || !dashboard_or_secret(req, res, *hooks)) {
            return;
        }
        const auto job = jobs::store().get(req.matches[1].str());
        if (!job) {
            api::send_error(res, 404, "no such job");
            return;
        }
        std::string bytes;
        if (job->image_file.empty() || !job->image.is_object() || !image::read_file(job->image_file, bytes)) {
            api::send_error(res, 404, "the job has no picture waiting for an answer");
            return;
        }
        // In place of the dashboard's policy (main.cpp puts it, and nosniff, on every answer before the handler):
        // opened as a document, the picture runs nothing and reaches nothing.
        res.headers.erase("Content-Security-Policy");
        res.set_header("Content-Security-Policy", "default-src 'none'; style-src 'unsafe-inline'; sandbox");
        res.set_header("Cache-Control", "no-store");
        res.set_header("Content-Disposition", "attachment");
        res.set_content(bytes, job->image.value("media_type", "application/octet-stream"));
    });

    // The caller's answer to a picture. accept: its bytes in base64 and the metadata; the caller writes them where it
    // keeps them (ai-desktop never writes into a vault). reject: nothing is kept. Either way the file goes.
    for (const char* answer : {"accept", "reject"}) {
        const bool accept = std::string(answer) == "accept";
        server.Post(std::string("/jobs/") + kIdPattern + "/image/" + answer,
                    [hooks, accept](const httplib::Request& req, httplib::Response& res) {
                        if (!own_host(req, res, hooks->port) || !dashboard_or_secret(req, res, *hooks)) {
                            return;
                        }
                        const std::string id = req.matches[1].str();
                        std::string bytes;
                        nlohmann::json meta;
                        if (const auto st = jobs::store().answer_image(id, accept, &bytes, &meta); !st.ok()) {
                            api::send_error(res, st.http, st.message);
                            return;
                        }
                        hooks->event("job", "jobs", id);
                        json out = {{"job_id", id}, {"image", meta}};
                        if (accept) {
                            out["data"] = image::base64_encode(bytes);
                        }
                        res.set_header("Cache-Control", "no-store");
                        api::send_json(res, 200, out);
                    });
    }

    // Stops a running job: an agent's process tree or the connection to a model ends.
    server.Post(std::string("/jobs/") + kIdPattern + "/cancel", [hooks](const httplib::Request& req,
                                                                        httplib::Response& res) {
        if (!own_host(req, res, hooks->port) || !dashboard_or_secret(req, res, *hooks)) {
            return;
        }
        const std::string id = req.matches[1].str();
        if (const auto st = jobs::store().cancel(id); !st.ok()) {
            api::send_error(res, st.http, st.message);
            return;
        }
        cancel_run(id);
        hooks->event("job", "jobs", id);
        const auto job = jobs::store().get(id);
        if (!job) {
            api::send_error(res, 404, "no such job");
            return;
        }
        api::send_json(res, 200, shown(*job, true));
    });
}

void shutdown() {
    {
        std::lock_guard<std::mutex> lock(g_cancel_mutex);
        for (auto& [id, cancel] : g_cancels) {
            cancel.stop();
        }
    }
    try {
        // The pictures waiting for an answer: the jobs end with the server, so nobody can answer them any more.
        image::sweep();
    } catch (...) {
        // The next start sweeps again.
    }
    try {
        for (const auto& line : worktree::sweep(worktree_root(), "the end of ai-desktop")) {
            std::cout << "ai-desktop: " << line << "\n";
        }
    } catch (const std::exception& e) {
        // The console handler calls this: nothing may escape. The next start sweeps again.
        std::cerr << "ai-desktop: removing the worktrees of the jobs failed: " << e.what() << "\n";
    }
}

void sweep_images() {
    try {
        if (const std::size_t removed = image::sweep(); removed > 0) {
            std::cout << "ai-desktop: removed " << removed << " picture(s) of image jobs of an earlier run\n";
        }
    } catch (const std::exception& e) {
        std::cerr << "ai-desktop: removing the pictures of earlier image jobs failed: " << e.what() << "\n";
    }
}

void sweep_worktrees() {
    // The list now, before the server takes a request: the worktree of a job started meanwhile is never in it.
    std::vector<std::filesystem::path> left = worktree::records(worktree_root());
    std::thread([left = std::move(left)] {
        try {
            const std::string when = "the start of ai-desktop after an end without cleanup";
            for (const auto& line : worktree::sweep(worktree_root(), left, when)) {
                std::cout << "ai-desktop: left by an earlier run: " << line << "\n";
            }
        } catch (const std::exception& e) {
            std::cerr << "ai-desktop: sweeping the worktrees of the jobs failed: " << e.what() << "\n";
        }
    }).detach();
}

}  // namespace ai_desktop::jobs_api
