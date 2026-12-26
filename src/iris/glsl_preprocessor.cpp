#include "metalrtx/glsl_preprocessor.hpp"
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <sstream>

namespace metalrtx_iris {

namespace {

std::string trim(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

bool is_ident_start(char c) {
    return std::isalpha(static_cast<unsigned char>(c)) || c == '_';
}

bool is_ident_char(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
}

// Recursive-descent integer evaluator for #if / #elif expressions.
class ExprParser {
public:
    explicit ExprParser(const std::string& s) : s_(s) {}

    int64_t parse() {
        int64_t v = parse_or();
        return v;
    }

private:
    void skip_ws() {
        while (i_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[i_]))) ++i_;
    }

    bool match(const char* tok) {
        skip_ws();
        size_t len = std::char_traits<char>::length(tok);
        if (s_.compare(i_, len, tok) == 0) {
            i_ += len;
            return true;
        }
        return false;
    }

    int64_t parse_or() {
        int64_t lhs = parse_and();
        while (match("||")) {
            int64_t rhs = parse_and();
            lhs = (lhs || rhs) ? 1 : 0;
        }
        return lhs;
    }

    int64_t parse_and() {
        int64_t lhs = parse_eq();
        while (match("&&")) {
            int64_t rhs = parse_eq();
            lhs = (lhs && rhs) ? 1 : 0;
        }
        return lhs;
    }

    int64_t parse_eq() {
        int64_t lhs = parse_rel();
        for (;;) {
            if (match("==")) lhs = (lhs == parse_rel()) ? 1 : 0;
            else if (match("!=")) lhs = (lhs != parse_rel()) ? 1 : 0;
            else break;
        }
        return lhs;
    }

    int64_t parse_rel() {
        int64_t lhs = parse_add();
        for (;;) {
            if (match("<=")) lhs = (lhs <= parse_add()) ? 1 : 0;
            else if (match(">=")) lhs = (lhs >= parse_add()) ? 1 : 0;
            else if (match("<")) lhs = (lhs < parse_add()) ? 1 : 0;
            else if (match(">")) lhs = (lhs > parse_add()) ? 1 : 0;
            else break;
        }
        return lhs;
    }

    int64_t parse_add() {
        int64_t lhs = parse_mul();
        for (;;) {
            if (match("+")) lhs += parse_mul();
            else if (match("-")) lhs -= parse_mul();
            else break;
        }
        return lhs;
    }

    int64_t parse_mul() {
        int64_t lhs = parse_unary();
        for (;;) {
            if (match("*")) lhs *= parse_unary();
            else if (match("/")) {
                int64_t rhs = parse_unary();
                lhs = (rhs != 0) ? (lhs / rhs) : 0;
            } else if (match("%")) {
                int64_t rhs = parse_unary();
                lhs = (rhs != 0) ? (lhs % rhs) : 0;
            } else break;
        }
        return lhs;
    }

    int64_t parse_unary() {
        skip_ws();
        if (match("!")) return parse_unary() ? 0 : 1;
        if (match("-")) return -parse_unary();
        if (match("+")) return parse_unary();
        if (match("(")) {
            int64_t v = parse_or();
            match(")");
            return v;
        }
        skip_ws();
        if (i_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[i_]))) {
            size_t start = i_;
            int base = 10;
            if (s_[i_] == '0' && i_ + 1 < s_.size() && (s_[i_ + 1] == 'x' || s_[i_ + 1] == 'X')) {
                base = 16;
                i_ += 2;
                start = i_;
                while (i_ < s_.size() && std::isxdigit(static_cast<unsigned char>(s_[i_]))) ++i_;
            } else {
                while (i_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[i_]))) ++i_;
            }
            std::string num = s_.substr(start, i_ - start);
            while (i_ < s_.size() && (s_[i_] == 'u' || s_[i_] == 'U' || s_[i_] == 'l' || s_[i_] == 'L')) ++i_;
            return num.empty() ? 0 : std::strtoll(num.c_str(), nullptr, base);
        }
        if (i_ < s_.size() && is_ident_start(s_[i_])) {
            while (i_ < s_.size() && is_ident_char(s_[i_])) ++i_;
            return 0; // undefined identifier evaluates to 0 per GLSL spec
        }
        return 0;
    }

    const std::string& s_;
    size_t i_ = 0;
};

struct CondFrame {
    bool parent_active;
    bool branch_active;
    bool any_taken;
};

} // namespace

void GlslPreprocessor::define(const std::string& name, const std::string& value) {
    Macro m;
    m.body = value;
    macros_[name] = m;
}

void GlslPreprocessor::undef(const std::string& name) {
    macros_.erase(name);
}

bool GlslPreprocessor::is_defined(const std::string& name) const {
    return macros_.find(name) != macros_.end();
}

void GlslPreprocessor::set_include_resolver(IncludeResolver resolver) {
    include_resolver_ = std::move(resolver);
}

std::string GlslPreprocessor::strip_comments(const std::string& src, bool keep_directive_comments) const {
    std::string out;
    out.reserve(src.size());
    bool in_block = false;
    bool in_line = false;
    size_t block_start = 0;
    for (size_t i = 0; i < src.size(); ++i) {
        char c = src[i];
        char next = (i + 1 < src.size()) ? src[i + 1] : '\0';
        if (in_line) {
            if (c == '\n') {
                in_line = false;
                out.push_back('\n');
            }
            continue;
        }
        if (in_block) {
            if (c == '*' && next == '/') {
                in_block = false;
                if (keep_directive_comments && i >= block_start) {
                    std::string body = src.substr(block_start, i - block_start);
                    if (body.find("DRAWBUFFERS") != std::string::npos ||
                        body.find("RENDERTARGETS") != std::string::npos) {
                        out.append("/*");
                        out.append(body);
                        out.append("*/");
                    } else if (body.find("Format") != std::string::npos &&
                               body.find("const") != std::string::npos) {
                        // Preserve OptiFine format constant declarations inside block comments.
                        std::istringstream bss(body);
                        std::string bl;
                        while (std::getline(bss, bl)) {
                            if (bl.find("const") != std::string::npos && bl.find("Format") != std::string::npos) {
                                out.append(bl);
                                out.push_back('\n');
                            }
                        }
                    } else {
                        for (char bc : body) {
                            if (bc == '\n') out.push_back('\n');
                        }
                    }
                }
                ++i;
            } else if (!keep_directive_comments && c == '\n') {
                out.push_back('\n');
            }
            continue;
        }
        if (c == '/' && next == '/') {
            in_line = true;
            ++i;
            continue;
        }
        if (c == '/' && next == '*') {
            in_block = true;
            block_start = i + 2;
            ++i;
            continue;
        }
        out.push_back(c);
    }
    return out;
}

std::string GlslPreprocessor::expand_macros(const std::string& line, int depth) const {
    if (depth > 8 || macros_.empty()) return line;
    std::string out;
    out.reserve(line.size());
    bool changed = false;

    size_t i = 0;
    while (i < line.size()) {
        if (!is_ident_start(line[i])) {
            out.push_back(line[i++]);
            continue;
        }
        size_t start = i;
        while (i < line.size() && is_ident_char(line[i])) ++i;
        std::string ident = line.substr(start, i - start);
        auto it = macros_.find(ident);
        if (it == macros_.end()) {
            out.append(ident);
            continue;
        }
        const Macro& m = it->second;
        if (!m.is_function) {
            out.append(m.body);
            changed = true;
            continue;
        }
        // Function-like macro invocation
        size_t j = i;
        while (j < line.size() && std::isspace(static_cast<unsigned char>(line[j]))) ++j;
        if (j >= line.size() || line[j] != '(') {
            out.append(ident);
            continue;
        }
        std::vector<std::string> args;
        ++j;
        int paren = 1;
        size_t arg_start = j;
        while (j < line.size() && paren > 0) {
            if (line[j] == '(') ++paren;
            else if (line[j] == ')') {
                --paren;
                if (paren == 0) {
                    std::string arg = trim(line.substr(arg_start, j - arg_start));
                    if (!m.params.empty() || !arg.empty()) args.push_back(arg);
                    ++j;
                    break;
                }
            } else if (line[j] == ',' && paren == 1) {
                args.push_back(trim(line.substr(arg_start, j - arg_start)));
                arg_start = j + 1;
            }
            ++j;
        }
        std::string body = m.body;
        std::string substituted;
        for (size_t k = 0; k < body.size();) {
            if (is_ident_start(body[k])) {
                size_t ps = k;
                while (k < body.size() && is_ident_char(body[k])) ++k;
                std::string tok = body.substr(ps, k - ps);
                auto pit = std::find(m.params.begin(), m.params.end(), tok);
                if (pit != m.params.end()) {
                    size_t idx = static_cast<size_t>(pit - m.params.begin());
                    substituted.append(idx < args.size() ? args[idx] : "");
                } else {
                    substituted.append(tok);
                }
            } else {
                substituted.push_back(body[k++]);
            }
        }
        out.append(substituted);
        i = j;
        changed = true;
    }
    return changed ? expand_macros(out, depth + 1) : out;
}

bool GlslPreprocessor::eval_condition(const std::string& expr) const {
    // Replace defined(NAME) and defined NAME with 1/0 before expanding remaining macros.
    std::string resolved;
    size_t i = 0;
    while (i < expr.size()) {
        if (expr.compare(i, 7, "defined") == 0 &&
            (i == 0 || !is_ident_char(expr[i - 1])) &&
            (i + 7 >= expr.size() || !is_ident_char(expr[i + 7]))) {
            i += 7;
            while (i < expr.size() && std::isspace(static_cast<unsigned char>(expr[i]))) ++i;
            bool has_paren = false;
            if (i < expr.size() && expr[i] == '(') {
                has_paren = true;
                ++i;
                while (i < expr.size() && std::isspace(static_cast<unsigned char>(expr[i]))) ++i;
            }
            size_t ns = i;
            while (i < expr.size() && is_ident_char(expr[i])) ++i;
            std::string name = expr.substr(ns, i - ns);
            if (has_paren) {
                while (i < expr.size() && std::isspace(static_cast<unsigned char>(expr[i]))) ++i;
                if (i < expr.size() && expr[i] == ')') ++i;
            }
            resolved.push_back(is_defined(name) ? '1' : '0');
            continue;
        }
        resolved.push_back(expr[i++]);
    }
    std::string expanded = expand_macros(resolved);
    return ExprParser(expanded).parse() != 0;
}

bool GlslPreprocessor::process(const std::string& source,
                               const std::string& filename,
                               std::string& out_source,
                               std::string& error_out,
                               int max_include_depth,
                               bool keep_directive_comments) {
    out_source.clear();
    error_out.clear();
    return process_internal(source, filename, out_source, error_out, 0, max_include_depth, keep_directive_comments);
}

bool GlslPreprocessor::process_internal(const std::string& source,
                                        const std::string& filename,
                                        std::string& out_source,
                                        std::string& error_out,
                                        int include_depth,
                                        int max_include_depth,
                                        bool keep_directive_comments) {
    if (include_depth > max_include_depth) {
        error_out = filename + ": maximum #include depth exceeded";
        return false;
    }

    std::string clean = strip_comments(source, keep_directive_comments);
    // Join backslash line continuations (common in BSL / Complementary multi-line #define macros)
    std::string joined;
    joined.reserve(clean.size());
    for (size_t i = 0; i < clean.size(); ++i) {
        if (clean[i] == '\\') {
            if (i + 1 < clean.size() && clean[i + 1] == '\n') {
                ++i;
                continue;
            }
            if (i + 2 < clean.size() && clean[i + 1] == '\r' && clean[i + 2] == '\n') {
                i += 2;
                continue;
            }
        }
        joined.push_back(clean[i]);
    }
    std::istringstream iss(joined);
    std::string line;
    std::vector<CondFrame> stack;

    auto is_active = [&stack]() -> bool {
        return stack.empty() || (stack.back().parent_active && stack.back().branch_active);
    };

    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::string t = trim(line);
        if (t.empty() || t[0] != '#') {
            if (is_active()) {
                out_source.append(expand_macros(line));
                out_source.push_back('\n');
            }
            continue;
        }

        size_t pos = 1;
        while (pos < t.size() && std::isspace(static_cast<unsigned char>(t[pos]))) ++pos;
        size_t ds = pos;
        while (pos < t.size() && is_ident_char(t[pos])) ++pos;
        std::string dir = t.substr(ds, pos - ds);
        std::string rest = trim(t.substr(pos));

        if (dir == "ifdef") {
            bool parent = is_active();
            bool cond = parent && is_defined(rest);
            stack.push_back({ parent, cond, cond });
        } else if (dir == "ifndef") {
            bool parent = is_active();
            bool cond = parent && !is_defined(rest);
            stack.push_back({ parent, cond, cond });
        } else if (dir == "if") {
            bool parent = is_active();
            bool cond = parent && eval_condition(rest);
            stack.push_back({ parent, cond, cond });
        } else if (dir == "elif") {
            if (stack.empty()) {
                error_out = filename + ": unmatched #elif";
                return false;
            }
            auto& top = stack.back();
            if (top.parent_active && !top.any_taken && eval_condition(rest)) {
                top.branch_active = true;
                top.any_taken = true;
            } else {
                top.branch_active = false;
            }
        } else if (dir == "else") {
            if (stack.empty()) {
                error_out = filename + ": unmatched #else";
                return false;
            }
            auto& top = stack.back();
            top.branch_active = top.parent_active && !top.any_taken;
            top.any_taken = true;
        } else if (dir == "endif") {
            if (stack.empty()) {
                error_out = filename + ": unmatched #endif";
                return false;
            }
            stack.pop_back();
        } else if (!is_active()) {
            continue;
        } else if (dir == "define") {
            size_t ns = 0;
            while (ns < rest.size() && is_ident_char(rest[ns])) ++ns;
            std::string name = rest.substr(0, ns);
            if (name.empty()) continue;
            Macro m;
            if (ns < rest.size() && rest[ns] == '(') {
                m.is_function = true;
                size_t close = rest.find(')', ns + 1);
                if (close == std::string::npos) {
                    error_out = filename + ": unterminated macro parameter list";
                    return false;
                }
                std::string plist = rest.substr(ns + 1, close - ns - 1);
                std::istringstream pss(plist);
                std::string p;
                while (std::getline(pss, p, ',')) {
                    std::string pt = trim(p);
                    if (!pt.empty()) m.params.push_back(pt);
                }
                m.body = trim(rest.substr(close + 1));
            } else {
                m.body = trim(rest.substr(ns));
            }
            macros_[name] = m;
        } else if (dir == "undef") {
            macros_.erase(rest);
        } else if (dir == "include") {
            std::string inc_path = rest;
            if (inc_path.size() >= 2 &&
                ((inc_path.front() == '"' && inc_path.back() == '"') ||
                 (inc_path.front() == '<' && inc_path.back() == '>'))) {
                inc_path = inc_path.substr(1, inc_path.size() - 2);
            }
            if (!include_resolver_) {
                error_out = filename + ": #include requested without resolver: " + inc_path;
                return false;
            }
            // Resolve relative paths against current filename directory when needed.
            auto normalize_rel = [](const std::string& p) -> std::string {
                std::vector<std::string> parts;
                size_t pos = 0;
                while (pos < p.size()) {
                    size_t slash = p.find('/', pos);
                    std::string seg = (slash == std::string::npos) ? p.substr(pos) : p.substr(pos, slash - pos);
                    pos = (slash == std::string::npos) ? p.size() : slash + 1;
                    if (seg.empty() || seg == ".") continue;
                    if (seg == "..") {
                        if (!parts.empty()) parts.pop_back();
                    } else {
                        parts.push_back(std::move(seg));
                    }
                }
                std::string out;
                for (size_t k = 0; k < parts.size(); ++k) {
                    if (k > 0) out.push_back('/');
                    out.append(parts[k]);
                }
                return out;
            };
            std::string inc_src;
            bool resolved_ok = include_resolver_(inc_path, inc_src);
            if (!resolved_ok && !inc_path.empty() && inc_path.front() == '/') {
                resolved_ok = include_resolver_(normalize_rel(inc_path.substr(1)), inc_src);
            }
            if (!resolved_ok) {
                size_t dir_end = filename.rfind('/');
                if (dir_end != std::string::npos) {
                    std::string rel = normalize_rel(filename.substr(0, dir_end + 1) + inc_path);
                    resolved_ok = include_resolver_(rel, inc_src);
                }
            }
            if (!resolved_ok) {
                error_out = filename + ": failed to resolve #include: " + inc_path;
                return false;
            }
            if (!process_internal(inc_src, inc_path, out_source, error_out,
                                  include_depth + 1, max_include_depth, keep_directive_comments)) {
                return false;
            }
        } else {
            // Preserve #version, #extension, #pragma, #line, etc.
            out_source.append(line);
            out_source.push_back('\n');
        }
    }

    if (!stack.empty()) {
        error_out = filename + ": unterminated conditional directive";
        return false;
    }
    return true;
}

} // namespace metalrtx_iris
