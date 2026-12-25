// The general rule about AI models: what the person wrote in plain words ("prefer Opus, no Fable"), read as a rule, and
// the file of this machine it lives in.

#include "model_rule.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <mutex>
#include <set>
#include <string_view>
#include <system_error>

#include "replace_file.hpp"
#include "usage.hpp"

namespace fs = std::filesystem;

namespace ai_desktop::model_rule {

const std::vector<std::string> kFamilies = {"fable", "opus", "sonnet", "haiku", "gpt", "gemini", "local"};

namespace {

using Families = std::vector<std::string>;

const Families kClaude = {"fable", "opus", "sonnet", "haiku"};
// What the word "cloud" names. A model of no known family runs there as well, see decide().
const Families kCloud = {"fable", "opus", "sonnet", "haiku", "gpt", "gemini"};
// What choose() takes when nothing else names a family that is allowed.
const Families kFallback = {"opus", "sonnet", "haiku", "fable"};

template <typename List>
bool contains(const List& list, const std::string& value) {
    return std::find(list.begin(), list.end(), value) != list.end();
}

const std::map<std::string, Families>& models() {
    static const std::map<std::string, Families> table = [] {
        std::map<std::string, Families> out = {
            {"claude", kClaude},    {"anthropic", kClaude}, {"gpt", {"gpt"}},      {"chatgpt", {"gpt"}},
            {"openai", {"gpt"}},    {"gemini", {"gemini"}}, {"google", {"gemini"}}, {"ollama", {"local"}},
            {"local", {"local"}},   {"lokal", {"local"}},   {"lokale", {"local"}},  {"lokales", {"local"}},
            {"lokalen", {"local"}}, {"lokaler", {"local"}},
        };
        for (const auto& name : kClaude) {
            out[name] = {name};
        }
        for (const char* word : {"cloud", "cloud-modell", "cloud-modelle", "cloud-modellen", "cloudmodell", "cloudmodelle",
                                 "cloudmodellen", "cloud-model", "cloud-models"}) {
            out[word] = kCloud;
        }
        return out;
    }();
    return table;
}

// "word word ..." -> one entry per word with `value`.
void add(std::map<std::string, std::string>& into, const std::string& value, std::string_view words) {
    std::size_t at = 0;
    while (at < words.size()) {
        const std::size_t end = std::min(words.find(' ', at), words.size());
        if (end > at) into[std::string(words.substr(at, end - at))] = value;
        at = end + 1;
    }
}

const std::map<std::string, std::string>& directives() {
    static const std::map<std::string, std::string> table = [] {
        std::map<std::string, std::string> out;
        add(out, "off", "kein keine keinen keinem keiner ohne nicht nie niemals aus gesperrt verboten weder");
        add(out, "off", "no without not never off neither banned forbidden");
        add(out, "off", "nichts nothing");
        add(out, "only", "nur alles alle ausschlie\xC3\x9Flich ausschliesslich only everything all exclusively");
        add(out, "prefer", "bevorzugt bevorzuge bevorzugen lieber m\xC3\xB6glichst moeglichst");
        add(out, "prefer", "prefer preferred preferably");
        return out;
    }();
    return table;
}

// Two words that are one instruction, looked up before the single words.
const std::map<std::string, std::string>& phrases() {
    static const std::map<std::string, std::string> table = {
        {"nichts au\xC3\x9F" "er", "only"}, {"nichts ausser", "only"}, {"nothing except", "only"},
        {"am liebsten", "prefer"},     {"alles au\xC3\x9F" "er", "off"}, {"alles ausser", "off"},
        {"alles ohne", "off"},         {"alle au\xC3\x9F" "er", "off"},  {"alle ausser", "off"},
        {"everything except", "off"},  {"everything but", "off"},        {"all except", "off"},
        {"all but", "off"},
    };
    return table;
}

// Words without a meaning of their own. None of them limits a rule: a time or a purpose ("bis Montag") is not here on
// purpose, a part that has one is unread.
bool is_filler(const std::string& word) {
    static const std::map<std::string, std::string> table = [] {
        std::map<std::string, std::string> out;
        add(out, "x", "momentan gerade aktuell derzeit zurzeit jetzt vorerst erstmal im in moment bitte mal ab");
        add(out, "x", "auf mit das die der den dem ein eine einen modell modelle modellen noch mehr auch gar");
        add(out, "x", "benutzen nutzen verwenden nehmen erlaubt ist sind");
        add(out, "x", "currently now for please on with the a an any model models use using allowed is are at to");
        return out;
    }();
    return table.count(word) != 0;
}

const std::map<std::string, std::string>& conjunctions() {
    static const std::map<std::string, std::string> table = {{"und", "and"}, {"and", "and"},  {"sowie", "and"},
                                                             {"&", "and"},   {"+", "and"},    {"oder", "or"},
                                                             {"or", "or"},   {"/", "or"},     {"nor", "or"}};
    return table;
}

// Words that end a part, as a comma does.
bool is_break(const std::string& word) {
    return word == "aber" || word == "but" || word == "sondern" || word == "-";
}

// The characters outside ASCII that matter, as bytes. Quotes and brackets that only surround a word: a blank.
constexpr std::string_view kBlanks[] = {
    "\xE2\x80\x9E", "\xE2\x80\x9C", "\xE2\x80\x9D",  // double quotes: low, left, right
    "\xE2\x80\x98", "\xE2\x80\x99", "\xE2\x80\x9A",  // single quotes: left, right, low
    "\xC2\xAB",     "\xC2\xBB",     "\xC2\xA0",      // guillemets, no-break space
};
// Characters outside ASCII that end a part.
constexpr std::string_view kSeparators[] = {
    "\xC2\xB7",      // middle dot
    "\xE2\x80\x93",  // en dash
    "\xE2\x80\x94",  // em dash
    "\xE2\x80\xA2",  // bullet
};

bool digit(char c) { return c >= '0' && c <= '9'; }
bool letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool space(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }

// Lower case for ASCII and the German umlauts; an umlaut written as a letter and a combining mark becomes one.
std::string lower(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        char c = text[i];
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        if (c == '\xC3' && i + 1 < text.size() &&
            (text[i + 1] == '\x84' || text[i + 1] == '\x96' || text[i + 1] == '\x9C')) {
            out += c;
            out += static_cast<char>(static_cast<unsigned char>(text[++i]) + 0x20);
        } else if ((c == 'a' || c == 'o' || c == 'u') && text.compare(i + 1, 2, "\xCC\x88") == 0) {
            out += c == 'a' ? "\xC3\xA4" : c == 'o' ? "\xC3\xB6" : "\xC3\xBC";
            i += 2;
        } else {
            out += c;
        }
    }
    return out;
}

struct Token {
    std::string word;  // lower case
    std::size_t from;  // first byte in the text
    std::size_t to;    // the byte after the last
};
using Part = std::vector<Token>;

template <std::size_t N>
std::size_t starts(const std::string& text, std::size_t at, const std::string_view (&list)[N]) {
    for (const auto entry : list) {
        if (text.compare(at, entry.size(), entry) == 0) return entry.size();
    }
    return 0;
}

// The text as parts (what commas, line ends, dashes and "aber" separate), each a list of words with their place.
std::vector<Part> parts_of(const std::string& text) {
    std::vector<Part> parts(1);
    std::size_t from = std::string::npos;
    const auto end_word = [&](std::size_t to) {
        if (from == std::string::npos) return;
        std::string word = lower(text.substr(from, to - from));
        if (is_break(word)) {
            parts.emplace_back();
        } else {
            parts.back().push_back({std::move(word), from, to});
        }
        from = std::string::npos;
    };
    std::size_t i = 0;
    while (i < text.size()) {
        const char c = text[i];
        // a dot inside "5.6" belongs to the word; every other dot ends the part
        const bool dot_inside = c == '.' && i > 0 && i + 1 < text.size() && digit(text[i - 1]) && digit(text[i + 1]);
        const std::size_t separator =
            (c == '\n' || ((c == ',' || c == ';' || c == '!' || c == '.') && !dot_inside)) ? 1
                                                                                            : starts(text, i, kSeparators);
        const std::size_t blank =
            (space(c) || std::string_view("\"'()[]:").find(c) != std::string_view::npos) ? 1 : starts(text, i, kBlanks);
        if (separator != 0) {
            end_word(i);
            parts.emplace_back();
            i += separator;
        } else if (blank != 0) {
            end_word(i);
            i += blank;
        } else if (c == '/' || c == '&' || c == '+' || c == '?') {
            end_word(i);
            parts.back().push_back({std::string(1, c), i, i + 1});
            ++i;
        } else {
            if (from == std::string::npos) from = i;
            ++i;
        }
    }
    end_word(text.size());
    return parts;
}

// "opus5", "opus-5.6", "gpt4": the name before the version, "" for another shape.
std::string stem_of(const std::string& word) {
    std::size_t at = 0;
    while (at < word.size() && letter(word[at])) ++at;
    const std::string stem = word.substr(0, at);
    if (at < word.size() && word[at] == '-') ++at;
    const bool version = at < word.size() && std::all_of(word.begin() + static_cast<std::ptrdiff_t>(at), word.end(),
                                                         [](char c) { return digit(c) || c == '.'; });
    return version ? stem : "";
}

// The families a word of the text names; `versioned`: it carries a version, which a rule does not look at.
Families model_word(const std::string& word, bool& versioned) {
    versioned = false;
    if (const auto it = models().find(word); it != models().end()) return it->second;
    if (std::any_of(word.begin(), word.end(), [](char c) { return digit(c) || c == '-'; })) {
        if (const auto it = models().find(stem_of(word)); it != models().end()) {
            versioned = true;
            return it->second;
        }
        if (const std::string name = family(word); !name.empty()) {
            versioned = true;
            return {name};
        }
    }
    return {};
}

bool is_number(const std::string& word) {
    return !word.empty() && digit(word[0]) &&
           std::all_of(word.begin(), word.end(), [](char c) { return digit(c) || c == '.'; });
}

enum class Kind { directive, model, join, filler, unknown };

struct Item {
    Kind kind = Kind::filler;
    std::string value;  // directive: off | only | prefer; join: and | or; unknown: the word
    Families families;  // model
    std::size_t from = 0;
    std::size_t to = 0;
};
using Items = std::vector<Item>;

// The words of a part with their meaning.
Items items_of(const Part& part, std::set<std::string>& versions) {
    Items items;
    bool neither = false;
    for (std::size_t i = 0; i < part.size(); ++i) {
        const Token& token = part[i];
        const Token* following = i + 1 < part.size() ? &part[i + 1] : nullptr;
        Item item;
        item.from = token.from;
        item.to = token.to;
        const auto phrase = following ? phrases().find(token.word + " " + following->word) : phrases().end();
        const auto directive = directives().find(token.word);
        const auto join = conjunctions().find(token.word);
        bool versioned = false;
        if (phrase != phrases().end()) {
            item.kind = Kind::directive;
            item.value = phrase->second;
            item.to = following->to;
            ++i;
        } else if (token.word == "noch" && neither) {
            item.kind = Kind::join;
            item.value = "or";
        } else if (directive != directives().end()) {
            item.kind = Kind::directive;
            item.value = directive->second;
            neither = neither || token.word == "weder";
        } else if (join != conjunctions().end()) {
            item.kind = Kind::join;
            item.value = join->second;
        } else if (Families families = model_word(token.word, versioned); !families.empty()) {
            // "Claude Opus" is one model
            if (families == kClaude && following && contains(kClaude, following->word)) {
                families = {following->word};
                item.to = following->to;
                ++i;
            }
            if (i + 1 < part.size() && is_number(part[i + 1].word)) {
                versioned = true;
                item.to = part[i + 1].to;
                ++i;
            }
            if (versioned) versions.insert(families.begin(), families.end());
            item.kind = Kind::model;
            item.families = std::move(families);
        } else if (!is_filler(token.word)) {
            item.kind = Kind::unknown;
            item.value = token.word;
        }
        items.push_back(std::move(item));
    }
    return items;
}

bool whole(const Items& items) {
    const auto has = [&](Kind kind) {
        return std::any_of(items.begin(), items.end(), [kind](const Item& item) { return item.kind == kind; });
    };
    return has(Kind::directive) && has(Kind::model);
}

// A part split where "und" joins two whole instructions ("kein Fable und bevorzugt Opus"), and only there: "kein Fable
// und Opus" stays one part.
std::vector<Items> clauses_of(const Items& items) {
    std::vector<Items> pieces(1);
    std::vector<Item> joins;
    for (const auto& item : items) {
        if (item.kind == Kind::join) {
            joins.push_back(item);
            pieces.emplace_back();
        } else {
            pieces.back().push_back(item);
        }
    }
    std::vector<Items> clauses;
    Items current = pieces[0];
    for (std::size_t i = 1; i < pieces.size(); ++i) {
        if (whole(current) && whole(pieces[i])) {
            clauses.push_back(std::move(current));
            current = pieces[i];
        } else {
            current.push_back(joins[i - 1]);
            current.insert(current.end(), pieces[i].begin(), pieces[i].end());
        }
    }
    clauses.push_back(std::move(current));
    return clauses;
}

struct Clause {
    std::string directive;
    bool strict = false;  // it wants something off or alone
    bool alone = false;   // it wants something alone, in words that may name what is not known here
    bool cloud = false;   // it speaks of the cloud as a whole
    Families families;    // in the order of the text
    std::string reason;   // why it is unread
    std::string word;     // the word that is not known
    std::size_t from = std::string::npos;
    std::size_t to = 0;
};

// Nothing for a part without a word that counts.
std::optional<Clause> read_clause(const Items& items) {
    Clause clause;
    int offs = 0;
    int models = 0;
    bool mixed = false, unlisted = false, joined_and = false, off_first = false;
    bool after_model = false, between = false;  // an instruction with a model on both sides: "Fable aus Opus an"
    std::optional<Kind> previous;               // the last item that is no filler
    for (const auto& item : items) {
        clause.to = std::max(clause.to, item.to);
        if (item.kind == Kind::filler) continue;
        clause.from = std::min(clause.from, item.from);
        switch (item.kind) {
            case Kind::unknown:
                if (clause.reason.empty()) {
                    clause.reason = "word";
                    clause.word = item.value;
                }
                break;
            case Kind::directive:
                mixed = mixed || (!clause.directive.empty() && clause.directive != item.value);
                offs += item.value == "off" ? 1 : 0;
                off_first = off_first || (item.value == "off" && clause.families.empty());
                after_model = after_model || !clause.families.empty();
                clause.strict = clause.strict || item.value != "prefer";
                clause.alone = clause.alone || item.value == "only";
                if (clause.directive.empty()) clause.directive = item.value;
                break;
            case Kind::join:
                joined_and = joined_and || item.value == "and";
                break;
            case Kind::model:
                unlisted = unlisted || previous == Kind::model;
                between = between || after_model;
                ++models;
                clause.cloud = clause.cloud || item.families == kCloud;
                for (const auto& name : item.families) {
                    if (!contains(clause.families, name)) clause.families.push_back(name);
                }
                break;
            case Kind::filler:
                break;
        }
        previous = item.kind;
    }
    if (!previous) return std::nullopt;
    if (clause.reason.empty()) {
        if (mixed || offs > 1) {
            clause.reason = "two_directives";
        } else if (clause.families.empty()) {
            clause.reason = "no_model";
        } else if (clause.directive.empty()) {
            clause.reason = "no_directive";
        } else if (unlisted || between || previous == Kind::join ||
                   (clause.directive == "off" && off_first && joined_and)) {
            // "kein Fable und Opus": is Opus off as well, or wanted?
            clause.reason = "unclear";
        } else if (clause.cloud && clause.directive == "only" && models == 1) {
            // "only the cloud" says nothing about which model there, but it does say: none of this machine
            clause.directive = "off";
            clause.families = {"local"};
        } else if (clause.cloud && clause.directive != "off") {
            clause.reason = "unclear";
        }
    }
    // "avoid the cloud", "Cloud?": no instruction that is known here, and too much to pass over
    clause.strict = clause.strict || (clause.cloud && clause.directive.empty());
    return clause;
}

std::vector<std::string> in_order(const std::set<std::string>& set) {
    std::vector<std::string> out;
    for (const auto& name : kFamilies) {
        if (set.count(name) != 0) out.push_back(name);
    }
    return out;
}

std::string trimmed(const std::string& text) {
    const auto first = std::find_if_not(text.begin(), text.end(), space);
    const auto last = std::find_if_not(text.rbegin(), text.rend(), space).base();
    return first < last ? std::string(first, last) : std::string();
}

// Why this text is no rule to keep, or "". (That it is UTF-8 the JSON it came in has shown.)
std::string refused(const std::string& text) {
    if (text.size() > kMaxText) {
        return "the text of the rule is longer than " + std::to_string(kMaxText) + " bytes";
    }
    for (const char c : text) {
        if ((static_cast<unsigned char>(c) < 0x20 && c != '\n' && c != '\t') || c == 0x7F) {
            return "the text of the rule holds a control character";
        }
    }
    return "";
}

// A tag of the bytes, to see that the file is another one than it was (no protection against anybody): FNV-1a.
std::string tag_of(const std::string& bytes) {
    std::uint64_t hash = 14695981039346656037ull;
    for (const char c : bytes) {
        hash = (hash ^ static_cast<unsigned char>(c)) * 1099511628211ull;
    }
    static const char* hex = "0123456789abcdef";
    std::string out;
    for (int shift = 60; shift >= 0; shift -= 4) out += hex[(hash >> shift) & 15];
    return out;
}

fs::path env_path(const char* name) {
#ifdef _WIN32
    const std::wstring wide(name, name + std::char_traits<char>::length(name));
    const wchar_t* value = _wgetenv(wide.c_str());
#else
    const char* value = std::getenv(name);
#endif
    return value && *value ? fs::path(value) : fs::path();
}

State unreadable(std::string error, std::string etag) {
    State out;
    out.state = "unreadable";
    out.rule.unreadable = true;
    out.error = std::move(error);
    out.etag = std::move(etag);
    return out;
}

}  // namespace

bool is_ollama_cloud(const std::string& id) {
    const std::string name = lower(trimmed(id));
    const std::size_t colon = name.rfind(':');
    if (colon == std::string::npos || name.find('/', colon) != std::string::npos) return false;
    const std::string tag = trimmed(name.substr(colon + 1));
    constexpr std::string_view kEnd = "-cloud";
    return tag == "cloud" || (tag.size() >= kEnd.size() && tag.compare(tag.size() - kEnd.size(), kEnd.size(), kEnd) == 0);
}

std::string family(const std::string& id, bool is_local) {
    const bool hosted = is_ollama_cloud(id);
    if (is_local && !hosted) return "local";
    std::vector<std::string> words(1);
    for (const char c : lower(id)) {
        if (digit(c) || letter(c)) {
            words.back() += c;
        } else if (!words.back().empty()) {
            words.emplace_back();
        }
    }
    const std::string& first = words[0];
    if (first.empty()) return "";
    const bool claude = contains(words, "claude");
    for (const auto& name : kClaude) {
        if (first == name || (claude && contains(words, name))) return name;
    }
    const bool o_model = first.size() > 1 && first[0] == 'o' && std::all_of(first.begin() + 1, first.end(), digit);
    if (first == "gpt" || first == "chatgpt" || first == "openai" || o_model) return "gpt";
    if (contains(words, "gemini")) return "gemini";
    return first == "local" && !hosted ? "local" : "";
}

Rule parse(const std::string& text) {
    Rule rule;
    rule.text = text;
    std::set<std::string> off, only, ask, versions;
    std::string last;  // the instruction of the clause before, when it was read
    for (const auto& part : parts_of(text)) {
        for (const auto& items : clauses_of(items_of(part, versions))) {
            auto clause = read_clause(items);
            if (!clause) continue;
            // "nur Opus, Sonnet": the list goes on. After an "off" it could be either, so it stays unread there.
            if (clause->reason == "no_directive" && !clause->cloud && !last.empty() && last != "off") {
                clause->directive = last;
                clause->reason.clear();
            }
            last = clause->reason.empty() ? clause->directive : "";
            if (!clause->reason.empty()) {
                rule.unread.push_back({text.substr(clause->from, clause->to - clause->from), clause->reason, clause->word});
                if (clause->strict) ask.insert(clause->families.begin(), clause->families.end());
                // "only ..." with a word that is not known: whatever it names, every model of the cloud may be meant
                if (clause->alone) ask.insert(kCloud.begin(), kCloud.end());
            } else if (clause->directive == "off") {
                off.insert(clause->families.begin(), clause->families.end());
            } else if (clause->directive == "only") {
                only.insert(clause->families.begin(), clause->families.end());
            } else {
                for (const auto& name : clause->families) {
                    if (!contains(rule.prefer, name)) rule.prefer.push_back(name);
                }
            }
        }
    }
    rule.off = in_order(off);
    rule.ask = in_order(ask);
    rule.versions = in_order(versions);
    if (!only.empty()) rule.only = in_order(only);
    std::set<std::string> conflicts;
    for (const auto& name : kFamilies) {
        const bool alone = only.count(name) != 0;
        const bool preferred = contains(rule.prefer, name);
        if ((off.count(name) != 0 && (alone || preferred)) ||
            (rule.only && preferred && !alone && name != "local")) {
            conflicts.insert(name);
        }
    }
    rule.conflicts = in_order(conflicts);
    return rule;
}

bool is_active(const Rule& rule) {
    return rule.unreadable || rule.only || !rule.off.empty() || !rule.prefer.empty() || !rule.ask.empty() ||
           !rule.unread.empty();
}

Decision decide(const Rule& rule, const std::string& family) {
    // One of no known family is spoken about when the whole cloud is.
    const auto covers = [&family](const Families& list) {
        return family.empty() ? std::all_of(kCloud.begin(), kCloud.end(),
                                            [&list](const std::string& name) { return contains(list, name); })
                              : contains(list, family);
    };
    if (covers(rule.off)) return {"off", "off"};
    if (rule.only && family != "local" && !contains(*rule.only, family)) return {"off", "only"};
    if (rule.unreadable && family != "local") return {"ask", "unreadable"};
    if (covers(rule.ask)) return {"ask", "unread"};
    return {};
}

bool no_cloud(const Rule& rule) {
    return std::none_of(kCloud.begin(), kCloud.end(), [&rule](const std::string& name) { return decide(rule, name).ok(); });
}

Chosen choose(const Rule& rule, const ChooseOptions& options) {
    const auto usable = [&](const std::string& name) {
        return !name.empty() && (!options.can || contains(*options.can, name)) && decide(rule, name).ok();
    };
    if (usable(options.recommended)) return {options.recommended, "recommended"};
    const std::string own = family(options.fallback, options.fallback_local);
    // `can` holds for the program's own model as well; one of a family nobody knows is a model of the cloud.
    const bool can_own = !options.can || (own.empty() ? std::any_of(options.can->begin(), options.can->end(),
                                                                    [](const std::string& name) { return contains(kCloud, name); })
                                                      : contains(*options.can, own));
    if (!is_active(rule)) {
        if (options.fallback.empty()) return {"", "none"};
        return can_own ? Chosen{options.fallback, "default"} : Chosen{"", "nothing_left"};
    }
    for (const auto& name : rule.prefer) {
        if (usable(name)) return {name, "prefer"};
    }
    if (!options.fallback.empty() && can_own && (!own.empty() || options.fallback_named) && decide(rule, own).ok()) {
        return {options.fallback, "default"};
    }
    const Families none;
    for (const Families* list : {rule.only ? &*rule.only : &none, &kFallback, &kFamilies}) {
        for (const auto& name : *list) {
            // a local model is never the answer to "the cloud model is off": it is another kind of answer
            if ((name != "local" || (rule.only && contains(*rule.only, "local"))) && usable(name)) return {name, "left"};
        }
    }
    return {"", "nothing_left"};
}

nlohmann::json to_json(const Rule& rule) {
    nlohmann::json unread = nlohmann::json::array();
    for (const auto& entry : rule.unread) {
        nlohmann::json one = {{"text", entry.text}, {"reason", entry.reason}};
        if (!entry.word.empty()) one["word"] = entry.word;
        unread.push_back(std::move(one));
    }
    return {{"active", is_active(rule)},
            {"unreadable", rule.unreadable},
            {"off", rule.off},
            {"only", rule.only ? nlohmann::json(*rule.only) : nlohmann::json(nullptr)},
            {"prefer", rule.prefer},
            {"ask", rule.ask},
            {"unread", std::move(unread)},
            {"conflicts", rule.conflicts},
            {"versions", rule.versions}};
}

fs::path path() {
    if (auto named = env_path("AI_MODEL_RULE_FILE"); !named.empty()) return named;
#ifdef _WIN32
    const fs::path home = env_path("USERPROFILE");
#else
    const fs::path home = env_path("HOME");
#endif
    return home.empty() ? fs::path() : home / ".local" / "share" / "ai-family" / "model-rule.json";
}

State current() {
    const fs::path file = path();
    std::string raw;
    const files::Read read = file.empty() ? files::Read::missing : files::read(file, raw);
    if (read == files::Read::missing) return {};
    if (read == files::Read::unreadable) return unreadable("the file cannot be read", "");
    std::string tag = tag_of(raw);
    if (raw.compare(0, 3, "\xEF\xBB\xBF") == 0) raw.erase(0, 3);
    const auto doc = nlohmann::json::parse(raw, nullptr, false);
    if (!doc.is_object()) return unreadable("it is no JSON object", std::move(tag));
    const auto string_at = [&doc](const char* key) {
        const auto it = doc.find(key);
        return it != doc.end() && it->is_string() ? it->get<std::string>() : std::string();
    };
    if (const auto it = doc.find("schema"); it == doc.end() || !it->is_number_integer() || *it != kSchema) {
        return unreadable("its schema is not known here (" + std::to_string(kSchema) + " is)", std::move(tag));
    }
    if (const auto it = doc.find("text"); it == doc.end() || !it->is_string()) {
        return unreadable("it has no text", std::move(tag));
    }
    const std::string text = string_at("text");
    if (std::string why = refused(text); !why.empty()) return unreadable(std::move(why), std::move(tag));
    State out;
    out.state = trimmed(text).empty() ? "none" : "ok";
    out.rule = parse(text);
    out.etag = std::move(tag);
    out.set_at = string_at("set_at");
    out.set_by = string_at("set_by");
    return out;
}

config::Status write(const std::string& text, const std::string& by, const std::string& expect) {
    if (const std::string why = refused(text); !why.empty()) return {400, why};
    const fs::path file = path();
    if (file.empty()) return {500, "there is no home folder to keep the rule in"};
    static std::mutex one_at_a_time;  // two tabs of the dashboard that save at once
    const std::lock_guard<std::mutex> lock(one_at_a_time);
    const State now = current();
    if (now.etag != expect) return {409, "the rule was changed meanwhile"};
    std::error_code ec;
    const std::string kept = trimmed(text);
    if (kept.empty()) {
        if (fs::remove(file, ec); ec) return {500, "the file of the rule cannot be removed: " + ec.message()};
        return {};
    }
    fs::create_directories(file.parent_path(), ec);
    if (ec) return {500, "the folder of the rule cannot be made: " + ec.message()};
    nlohmann::ordered_json doc;
    doc["schema"] = kSchema;
    doc["text"] = kept;
    doc["set_at"] = usage::now_iso8601();
    doc["set_by"] = by;
    if (const std::string why = files::replace(file, doc.dump(2) + "\n"); !why.empty()) return {500, why};
    return {};
}

}  // namespace ai_desktop::model_rule
