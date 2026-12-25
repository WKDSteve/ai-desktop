// The image job: a small picture (a badge) from a short prompt, with its options, its prompt, the check of an SVG and
// the file it is kept in until the caller accepts or rejects it.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "config.hpp"

// A job of the kind `image` (docs/JOBS.md "Images"): a short prompt such as "a red star on a horse" becomes a square
// badge. The default backend is an SVG drawn by a local model (Ollama or a custom model on a loopback address): the
// prompt never leaves the machine. The setting `image_backend` = `openai` sends it to OpenAI's Images API
// (gpt-image) instead; nothing else does. The SVG is checked against a list of allowed elements and attributes (no
// script, no style element, no reference outside the document) before it is kept; a caller shows it as `<img>` only.
// The picture is kept in a file of the config folder until the caller accepts it (it gets the bytes, the file goes) or
// rejects it (the file goes); ai-desktop never writes into a vault.
namespace ai_desktop::image {

constexpr const char* kKind = "image";
// The schema of the `image` of a job.
constexpr const char* kSchema = "ai-desktop-image/1";
// The styles a request may ask for; one so far.
constexpr const char* kStyles[] = {"badge"};
// The edge lengths (pixels) a request may ask for; the default is kDefaultSize.
constexpr int kSizes[] = {64, 128, 256, 512, 1024};
constexpr int kDefaultSize = 256;
// The prompt of an image is a short text, not a task file.
constexpr std::size_t kMaxPromptBytes = 2000;
// An SVG of a badge is small; a larger answer is refused, not cut.
constexpr std::size_t kMaxSvgBytes = 64 * 1024;
constexpr std::size_t kMaxSvgElements = 4000;
constexpr std::size_t kMaxSvgDepth = 64;
// At most this many <use> elements, none pointing to one that holds a <use> (check_svg).
constexpr std::size_t kMaxSvgUses = 32;
// A PNG of OpenAI (1024x1024) is about 1-3 MiB.
constexpr std::size_t kMaxPngBytes = 8 * 1024 * 1024;

// The backends (the setting image_backend).
constexpr const char* kBackendSvg = "svg";
constexpr const char* kBackendOpenAI = "openai";
// The models of OpenAI's Images API a job may name; the first is the default.
constexpr const char* kOpenAIModels[] = {"gpt-image-1", "gpt-image-1-mini"};
// The only size every gpt-image model draws square.
constexpr int kOpenAISize = 1024;

// What a request asks for (the field `image` of POST /jobs).
struct Options {
    int size = kDefaultSize;
    std::string style = "badge";
};

// Checks the field `image` of a request: an object with `size` (one of kSizes) and `style` (one of kStyles), both
// optional, no other key. `out` gets them with the defaults filled in. 400 with a message, or ok.
config::Status parse_options(const nlohmann::json& value, Options& out);
nlohmann::json options_json(const Options& options);

// Is `model` one of kOpenAIModels?
bool is_openai_model(const std::string& model);

// The prompt and the system text of an SVG drawn by a language model: the request's text as data, the size, the
// style and the rules of the answer (one SVG document, only shapes, nothing external).
std::string svg_prompt(const std::string& text, const Options& options);
std::string svg_system();

// The prompt that goes to OpenAI's Images API: the style of a badge and the person's text.
std::string openai_prompt(const std::string& text, const Options& options);

// The SVG document in the answer of a model: from the first `<svg` to the last `</svg>` (a ```svg fence or words
// around it are left out). Empty when there is none.
std::string extract_svg(const std::string& output);

// "" when `svg` is a document ai-desktop keeps, else why not. The rules: at most kMaxSvgBytes, the character rule of
// the jobs, one root `<svg>` with xmlns of SVG and a viewBox; only the elements and attributes of an allow-list (shapes,
// groups, gradients, clip paths, text); no `on...` attribute, no style element, no DOCTYPE, entity, CDATA or
// processing instruction (an XML declaration at the very start is allowed); `href` only to `#id` of this document;
// no `url(...)` but `url(#id)`; no character reference but `&amp; &lt; &gt; &quot; &apos;`; at most kMaxSvgUses
// `<use>`, none pointing to an element that holds a `<use>`.
std::string check_svg(const std::string& svg);

// "" when `bytes` start like a PNG and are at most kMaxPngBytes, else why not.
std::string check_png(const std::string& bytes);

// Base64 of RFC 4648 (with padding).
std::string base64_encode(const std::string& bytes);
// False when `text` is not base64 (white space is skipped).
bool base64_decode(const std::string& text, std::string& out);

// The folder of the pictures waiting for an answer (`<config>/images`).
std::string folder();
// Writes the picture of a run into the folder: `<id>-<run>.<svg|png>`, a new file (an old one of that name is removed
// first). "" and `path` set, or why not.
std::string write_file(const std::string& id, std::uint64_t run, const std::string& format, const std::string& bytes,
                       std::string& path);
// Reads a picture written by write_file(). False when it is gone, or no longer a picture ai-desktop keeps: a regular
// file directly in the folder (no link, the folder neither), within its size, that passes check_svg() or check_png().
bool read_file(const std::string& path, std::string& bytes);
// Removes a picture (nothing when `path` is empty or the file is gone already). Only files inside folder().
void remove_file(const std::string& path);
// Removes every picture of the folder: at the start (the jobs of an earlier run are gone, so are their answers) and at
// the end of ai-desktop. Returns how many it removed.
std::size_t sweep();

// The metadata of a kept picture, as the job shows it (`image`).
nlohmann::json metadata(const std::string& format, const std::string& bytes, const std::string& path,
                        const Options& options, int width, const std::string& backend, const std::string& model);

}  // namespace ai_desktop::image
