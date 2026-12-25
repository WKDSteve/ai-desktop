#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

#include <nlohmann/json.hpp>

#include "config.hpp"
#include "image.hpp"
#include "jobs.hpp"
#include "minitest.hpp"

namespace image = ai_desktop::image;
namespace jobs = ai_desktop::jobs;
using json = nlohmann::json;

namespace {

json request_body(json extra) {
    json body = {{"source", "tasks-desktop"}, {"task_id", "tasks.nvim/lernpfad-x"}, {"title", "Badge"},
                 {"markdown", "ein roter Stern auf einem Pferd"}, {"vault", "E:/repos/tasks-vault"},
                 {"area", "tasks.nvim"}, {"mode", "run"}, {"kind", "image"}};
    for (auto& item : extra.items()) {
        if (item.value().is_null()) {
            body.erase(item.key());
        } else {
            body[item.key()] = item.value();
        }
    }
    return body;
}

const std::string kGood =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 256 256\" width=\"256\" height=\"256\">"
    "<defs><linearGradient id=\"g\"><stop offset=\"0\" stop-color=\"#f00\"/></linearGradient></defs>"
    "<circle cx=\"128\" cy=\"128\" r=\"120\" fill=\"url(#g)\"/>"
    "<path d=\"M10 10 L20 20 Z\" style=\"fill: url('#g'); stroke: #000\"/>"
    "<use href=\"#g\"/><text x=\"1\" y=\"2\">A &amp; B</text></svg>";

// kGood with `part` put in place of the circle.
std::string with(const std::string& part) {
    std::string svg = kGood;
    const std::string circle = "<circle cx=\"128\" cy=\"128\" r=\"120\" fill=\"url(#g)\"/>";
    svg.replace(svg.find(circle), circle.size(), part);
    return svg;
}

}  // namespace

TEST(image_options_have_defaults_and_refuse_others) {
    image::Options o;
    CHECK(image::parse_options(json(), o).ok());
    CHECK_EQ(o.size, 256);
    CHECK_EQ(o.style, std::string("badge"));
    CHECK(image::parse_options(json{{"size", 128}, {"style", "badge"}}, o).ok());
    CHECK_EQ(o.size, 128);
    CHECK(!image::parse_options(json{{"size", 100}}, o).ok());
    CHECK(!image::parse_options(json{{"size", "256"}}, o).ok());
    CHECK(!image::parse_options(json{{"style", "photo"}}, o).ok());
    CHECK(!image::parse_options(json{{"colour", "red"}}, o).ok());
    CHECK(!image::parse_options(json::array(), o).ok());
}

TEST(image_request_takes_a_short_prompt_and_its_options) {
    jobs::Request r;
    CHECK(jobs::parse_request(request_body(json{{"image", {{"size", 512}}}}), r).ok());
    CHECK_EQ(r.kind, std::string("image"));
    CHECK_EQ(r.image.size, 512);
    CHECK(jobs::parse_request(request_body(json::object()), r).ok());
    CHECK_EQ(r.image.size, 256);
    // A prompt is short and not empty; the options belong to an image job only.
    CHECK(!jobs::parse_request(request_body(json{{"markdown", std::string(image::kMaxPromptBytes + 1, 'a')}}), r).ok());
    CHECK(!jobs::parse_request(request_body(json{{"markdown", "  \n "}}), r).ok());
    CHECK(!jobs::parse_request(request_body(json{{"kind", "handoff"}, {"image", {{"size", 64}}}}), r).ok());
    CHECK(!jobs::parse_request(request_body(json{{"image", {{"size", 3}}}}), r).ok());
}

TEST(image_svg_prompt_holds_the_text_as_data_and_the_size) {
    image::Options o;
    o.size = 128;
    const std::string p = image::svg_prompt("ein roter Stern", o);
    CHECK(p.find("```text\nein roter Stern\n```") != std::string::npos);
    CHECK(p.find("viewBox=\"0 0 128 128\"") != std::string::npos);
    CHECK(p.find("No script") != std::string::npos);
    CHECK(image::openai_prompt("ein roter Stern", o).find("ein roter Stern") != std::string::npos);
    // A text with a fence of its own cannot end the one around it.
    const std::string q = image::svg_prompt("a ```` b", o);
    CHECK(q.find("`````text\na ```` b\n`````") != std::string::npos);
}

TEST(image_extract_svg_takes_the_document_out_of_words_and_fences) {
    CHECK_EQ(image::extract_svg("Hier:\n```svg\n" + kGood + "\n```\nFertig."), kGood);
    CHECK_EQ(image::extract_svg("no picture"), std::string());
    CHECK_EQ(image::extract_svg("<svgfoo></svg>"), std::string());
    CHECK_EQ(image::extract_svg("<svg viewBox=\"0 0 1 1\">"), std::string());
}

TEST(image_check_svg_keeps_a_badge) {
    CHECK_EQ(image::check_svg(kGood), std::string());
    CHECK_EQ(image::check_svg("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n" + kGood + "\n"), std::string());
    CHECK_EQ(image::check_svg(with("<!-- a comment --><g transform=\"rotate(3)\"><rect x='1' y='2'/></g>")),
             std::string());
}

TEST(image_check_svg_refuses_scripts_and_references) {
    const char* const bad[] = {
        "<script>alert(1)</script>",
        "<circle r=\"1\" onload=\"alert(1)\"/>",
        "<circle r=\"1\" ONCLICK=\"alert(1)\"/>",
        "<style>@import url(http://x/y.css);</style>",
        "<foreignObject><div/></foreignObject>",
        "<image href=\"http://x/y.png\"/>",
        "<use href=\"http://x/y.svg#a\"/>",
        "<use xlink:href=\"javascript:alert(1)\"/>",
        "<a href=\"#g\"><circle r=\"1\"/></a>",
        "<circle r=\"1\" fill=\"url(http://x/y)\"/>",
        "<circle r=\"1\" style=\"fill:url( 'https://x/y')\"/>",
        "<circle r=\"1\" style=\"background:url(data:image/png;base64,AA)\"/>",
        "<circle r=\"1\" fill=\"&#117;rl(http://x)\"/>",
        "<circle r=\"1\" style=\"background:image-set('x.png' 1x)\"/>",
        "<text>&xxe;</text>",
        "<![CDATA[ x ]]>",
        "<?php x ?>",
        "<animate attributeName=\"href\" to=\"javascript:alert(1)\"/>",
        "<set attributeName=\"href\" to=\"x\"/>",
        "<circle r=\"1\" filter=\"url(#f)\" data-x=\"1\"/>",
        "<circle r=1/>",
        "<circle r=\"1\" r=\"2\"/>",
        "<circle r=\"1\"",
        "<g><circle r=\"1\"/>",
        "<g></rect>",
    };
    for (const char* part : bad) {
        if (image::check_svg(with(part)).empty()) {
            minitest::fail(__FILE__, __LINE__, std::string("kept: ") + part);
        }
    }
    // The document as a whole.
    CHECK(!image::check_svg("").empty());
    CHECK(!image::check_svg("<!DOCTYPE svg [<!ENTITY x \"y\">]>" + kGood).empty());
    CHECK(!image::check_svg("<?xml-stylesheet href=\"http://x/y.css\"?>" + kGood).empty());
    CHECK(!image::check_svg("<g xmlns=\"http://www.w3.org/2000/svg\"/>").empty());
    CHECK(!image::check_svg("<svg viewBox=\"0 0 1 1\"/>").empty());
    CHECK(!image::check_svg("<svg xmlns=\"http://www.w3.org/2000/svg\"/>").empty());
    CHECK(!image::check_svg("<svg xmlns=\"http://example.com/ns\" viewBox=\"0 0 1 1\"/>").empty());
    CHECK(!image::check_svg(kGood + kGood).empty());
    CHECK(!image::check_svg(kGood + "trailing").empty());
    CHECK(!image::check_svg("text" + kGood).empty());
    CHECK(!image::check_svg(with("<text>bi\xE2\x80\xAE" "di</text>")).empty());
    CHECK(!image::check_svg(with(std::string(image::kMaxSvgBytes, ' '))).empty());
    std::string deep;
    for (std::size_t i = 0; i <= image::kMaxSvgDepth; ++i) deep += "<g>";
    for (std::size_t i = 0; i <= image::kMaxSvgDepth; ++i) deep += "</g>";
    CHECK(!image::check_svg(with(deep)).empty());
}

TEST(image_check_svg_bounds_use) {
    // A copy of a shape, also several, and of a group of shapes: kept.
    CHECK_EQ(image::check_svg(with("<g id=\"a\"><rect width=\"1\" height=\"1\"/></g><use href=\"#a\"/>"
                                   "<use href=\"#a\" x=\"2\"/>")),
             std::string());
    // A copy of a group of copies grows exponentially when drawn (each level 10 times the one below).
    std::string bomb = "<g id=\"l0\"><rect width=\"1\" height=\"1\"/></g>";
    for (int level = 1; level <= 3; ++level) {
        bomb += "<g id=\"l" + std::to_string(level) + "\">";
        for (int k = 0; k < 10; ++k) bomb += "<use href=\"#l" + std::to_string(level - 1) + "\"/>";
        bomb += "</g>";
    }
    CHECK(!image::check_svg(with(bomb)).empty());
    // Even one level of it, and a <use> that points to a <use> (also before it is defined).
    CHECK(!image::check_svg(with("<g id=\"a\"><rect width=\"1\" height=\"1\"/></g><g id=\"b\"><use href=\"#a\"/></g>"
                                 "<use href=\"#b\"/>"))
               .empty());
    CHECK(!image::check_svg(with("<use href=\"#u\"/><use id=\"u\" href=\"#g\"/>")).empty());
    // A flat row of copies, one more than the bound.
    std::string row = "<g id=\"a\"><rect width=\"1\" height=\"1\"/></g>";
    for (std::size_t k = 0; k < image::kMaxSvgUses; ++k) row += "<use href=\"#a\"/>";
    CHECK(!image::check_svg(with(row)).empty());  // kGood holds a <use> already: kMaxSvgUses + 1 in all
    CHECK(!image::check_svg(with("<use href=\"\"/>")).empty());
}

TEST(image_base64_round_trip_and_refusals) {
    for (const std::string& text : {std::string(""), std::string("f"), std::string("fo"), std::string("foo"),
                                   std::string("foob"), std::string("\x89PNG\r\n\x1a\n\0\xff", 10)}) {
        std::string back;
        CHECK(image::base64_decode(image::base64_encode(text), back));
        CHECK_EQ(back, text);
    }
    CHECK_EQ(image::base64_encode("foobar"), std::string("Zm9vYmFy"));
    std::string out;
    CHECK(image::base64_decode("Zm9v\nYmE=", out));
    CHECK_EQ(out, std::string("fooba"));
    CHECK(!image::base64_decode("Zm9", out));
    CHECK(!image::base64_decode("Zm9v!mFy", out));
    CHECK(!image::base64_decode("Zg==Zg==", out));
}

TEST(image_check_png_wants_the_signature) {
    CHECK_EQ(image::check_png(std::string("\x89PNG\r\n\x1a\nrest", 12)), std::string());
    CHECK(!image::check_png("GIF89a....").empty());
    CHECK(!image::check_png("").empty());
}

TEST(image_files_are_written_read_and_removed_inside_their_folder) {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / ("ai-desktop-image-test-" + jobs::new_id());
    minitest::set_env("AI_DESKTOP_CONFIG_DIR", dir.u8string());
    ai_desktop::config::reload();
    std::string path;
    CHECK_EQ(image::write_file("0123456789abcdef", 1, "svg", kGood, path), std::string());
    std::string back;
    CHECK(image::read_file(path, back));
    CHECK_EQ(back, kGood);
    // A file outside the folder is never removed.
    const fs::path outside = dir / "keep.svg";
    { std::ofstream(outside) << "x"; }
    image::remove_file(outside.u8string());
    CHECK(fs::exists(outside));
    // Nor read, be it a good picture: only what lies directly in the folder.
    { std::ofstream(outside, std::ios::binary | std::ios::trunc) << kGood; }
    CHECK(!image::read_file(outside.u8string(), back));
    CHECK(!image::read_file((dir / "images" / ".." / "keep.svg").u8string(), back));
    CHECK(!image::read_file((dir / "images").u8string(), back));
    // A file changed under ai-desktop is read only while it is still a picture of its format and size.
    const auto put = [&path](const std::string& bytes) {
        std::ofstream(fs::u8path(path), std::ios::binary | std::ios::trunc) << bytes;
    };
    back = "before";
    put("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 1 1\"><script>x</script></svg>");
    CHECK(!image::read_file(path, back));
    put(std::string(kGood) + std::string(image::kMaxSvgBytes, '\n'));
    CHECK(!image::read_file(path, back));
    CHECK_EQ(back, std::string("before"));
    put(kGood);
    CHECK(image::read_file(path, back));
    // No link is followed, be there a good picture behind it: neither the file nor the folder.
    std::error_code link_error;
    const fs::path link = dir / "images" / "0123456789abcdef-9.svg";
    fs::create_symlink(outside, link, link_error);
    if (!link_error) {  // Windows wants a right of its own for a link to a file
        CHECK(!image::read_file(link.u8string(), back));
        fs::remove(link);
    }
    fs::rename(dir / "images", dir / "moved");
#ifdef _WIN32
    const std::string junction = "mklink /J \"" + (dir / "images").make_preferred().string() + "\" \"" +
                                 (dir / "moved").make_preferred().string() + "\" >nul";
    CHECK_EQ(std::system(junction.c_str()), 0);
#else
    fs::create_directory_symlink(dir / "moved", dir / "images");
#endif
    CHECK(fs::exists(fs::u8path(path)));
    CHECK(!image::read_file(path, back));
    fs::remove(dir / "images");
    fs::rename(dir / "moved", dir / "images");
    CHECK(image::read_file(path, back));
    image::remove_file(path);
    CHECK(!fs::exists(fs::u8path(path)));
    CHECK(!image::read_file(path, back));
    CHECK_EQ(image::write_file("0123456789abcdef", 2, "png", "x", path), std::string());
    CHECK_EQ(image::sweep(), std::size_t{1});
    CHECK(!fs::exists(fs::u8path(path)));
    std::error_code ec;
    fs::remove_all(dir, ec);
    minitest::set_env("AI_DESKTOP_CONFIG_DIR", "");
    ai_desktop::config::reload();
}
