#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

#include "config.hpp"
#include "minitest.hpp"
#include "profile.hpp"

namespace fs = std::filesystem;
namespace profile = ai_desktop::profile;
namespace config = ai_desktop::config;

namespace {

struct Project {
    fs::path root = minitest::make_temp_dir("profile");
    fs::path dir = root / "Kunde" / "app";
    Project() { fs::create_directories(dir); }
    ~Project() { minitest::remove_tree(root); }
    void write(const std::string& name, const std::string& text) const {
        std::ofstream(dir / name, std::ios::binary) << text;
    }
    std::string path() const { return dir.u8string(); }
};

std::string error_of(const std::string& project) {
    profile::Profile out;
    const auto st = profile::load(project, out);
    CHECK_EQ(st.http, 400);
    CHECK(out.files.empty() && out.text.empty());
    return st.message;
}

bool has(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

}  // namespace

TEST(profile_takes_agents_md_and_user_md) {
    Project project;
    project.write("AGENTS.md", "\xEF\xBB\xBFUse tabs.");
    project.write("CLAUDE.md", "not read beside AGENTS.md");
    project.write("USER.md", "Answer in German.");
    profile::Profile out;
    CHECK(profile::load(project.path(), out).ok());
    CHECK(out.files == (std::vector<std::string>{"AGENTS.md", "USER.md"}));
    CHECK_EQ(out.text, std::string("Project profile, from AGENTS.md:\n\nUse tabs.\n\n"
                                   "Project profile, from USER.md:\n\nAnswer in German."));
    CHECK_EQ(profile::with_system(out, "Be brief."), out.text + "\n\nBe brief.");
    CHECK_EQ(profile::with_system(out, ""), out.text);
    CHECK_EQ(profile::with_system({}, "Be brief."), std::string("Be brief."));
}

TEST(profile_takes_claude_md_without_an_agents_md) {
    Project project;
    project.write("AGENTS.md", " \n");
    project.write("CLAUDE.md", "Use tabs.");
    profile::Profile out;
    CHECK(profile::load(project.path(), out).ok());
    CHECK(out.files == (std::vector<std::string>{"CLAUDE.md"}));
}

TEST(profile_names_what_is_wrong_with_the_project) {
    Project project;
    CHECK(has(error_of(project.path()), "no profile"));
    CHECK(has(error_of("app"), "absolute path"));
    CHECK(has(error_of("//server/share"), "network path"));
    CHECK(has(error_of("\\\\server\\share"), "network path"));
    CHECK(has(error_of(project.path() + "/none"), "not a folder"));
    CHECK(has(error_of(project.path() + "\n"), "control character"));
    project.write("USER.md", "\xFF\xFE");
    CHECK(has(error_of(project.path()), "USER.md is not UTF-8"));
}

TEST(profile_has_a_limit_for_one_file_and_for_all) {
    Project project;
    project.write("AGENTS.md", std::string(profile::kMaxBytes, 'a'));
    profile::Profile out;
    CHECK(profile::load(project.path(), out).ok());
    project.write("USER.md", "b");
    CHECK(has(error_of(project.path()), "32769 bytes together, at most 32768"));
    project.write("AGENTS.md", std::string(profile::kMaxBytes + 1, 'a'));
    CHECK(has(error_of(project.path()), "AGENTS.md has 32769 bytes"));
}

TEST(profile_does_not_follow_a_link_out_of_the_project) {
    Project project;
    std::ofstream(project.root / "secret.txt") << "a secret";
    std::error_code ec;
    fs::create_symlink(project.root / "secret.txt", project.dir / "AGENTS.md", ec);
    if (ec) {
        std::cout << "    n/a  this account may not create symbolic links\n";
        return;
    }
    CHECK(has(error_of(project.path()), "leads out of the project"));
    fs::remove(project.dir / "AGENTS.md");
    project.write("RULES.md", "Use tabs.");
    fs::create_symlink(project.dir / "RULES.md", project.dir / "AGENTS.md");
    profile::Profile out;
    CHECK(profile::load(project.path(), out).ok());
    CHECK(has(out.text, "Use tabs."));
}

TEST(profile_is_private_below_a_private_area) {
    Project project;
    minitest::set_env("AI_DESKTOP_CONFIG_DIR", (project.root / "config").string());
    minitest::set_env("AI_DESKTOP_PRIVATE_AREAS", "other");
    config::reload();
    CHECK(!profile::is_private(project.path()));
    minitest::set_env("AI_DESKTOP_PRIVATE_AREAS", "other,kunde");
    config::reload();
    CHECK(profile::is_private(project.path()));
    minitest::set_env("AI_DESKTOP_PRIVATE_AREAS", "");
    config::reload();
}
