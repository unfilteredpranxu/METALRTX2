#include "metalrtx/iris_expr.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>

namespace metalrtx_iris {

namespace {

constexpr int kMaxDepth = 32;
constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;
constexpr float kRadToDeg = 180.0f / kPi;

inline float finite_or_zero(float v) {
    return (std::isnan(v) || std::isinf(v)) ? 0.0f : v;
}

inline bool is_id_start(unsigned char c) {
    return std::isalpha(c) || c == '_';
}

inline bool is_id_char(unsigned char c) {
    return std::isalnum(c) || c == '_' || c == '.';
}

class ExprEvaluator {
public:
    ExprEvaluator(const std::string& expr,
                  const std::map<std::string, float>& env,
                  std::map<std::string, float>* smooth_state,
                  const std::string& smooth_key,
                  float dt)
        : s_(expr), env_(env), smooth_state_(smooth_state), smooth_key_(smooth_key), dt_(dt) {}

    float parse() {
        float v = parse_ternary(0);
        return finite_or_zero(v);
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

    bool match_op1(char ch, char not_followed_by = '\0') {
        skip_ws();
        if (i_ < s_.size() && s_[i_] == ch) {
            if (not_followed_by != '\0' && i_ + 1 < s_.size() && s_[i_ + 1] == not_followed_by) {
                return false;
            }
            ++i_;
            return true;
        }
        return false;
    }

    float parse_ternary(int depth) {
        if (depth > kMaxDepth) return 0.0f;
        float cond = parse_or(depth + 1);
        if (match("?")) {
            float a = parse_ternary(depth + 1);
            if (!match(":")) return 0.0f;
            float b = parse_ternary(depth + 1);
            return (cond != 0.0f) ? a : b;
        }
        return cond;
    }

    float parse_or(int depth) {
        if (depth > kMaxDepth) return 0.0f;
        float lhs = parse_and(depth + 1);
        while (match("||")) {
            float rhs = parse_and(depth + 1);
            lhs = (lhs != 0.0f || rhs != 0.0f) ? 1.0f : 0.0f;
        }
        return lhs;
    }

    float parse_and(int depth) {
        if (depth > kMaxDepth) return 0.0f;
        float lhs = parse_eq(depth + 1);
        while (match("&&")) {
            float rhs = parse_eq(depth + 1);
            lhs = (lhs != 0.0f && rhs != 0.0f) ? 1.0f : 0.0f;
        }
        return lhs;
    }

    float parse_eq(int depth) {
        if (depth > kMaxDepth) return 0.0f;
        float lhs = parse_rel(depth + 1);
        for (;;) {
            if (match("==")) lhs = (std::fabs(lhs - parse_rel(depth + 1)) <= 1e-6f) ? 1.0f : 0.0f;
            else if (match("!=")) lhs = (std::fabs(lhs - parse_rel(depth + 1)) > 1e-6f) ? 1.0f : 0.0f;
            else break;
        }
        return lhs;
    }

    float parse_rel(int depth) {
        if (depth > kMaxDepth) return 0.0f;
        float lhs = parse_add(depth + 1);
        for (;;) {
            if (match("<=")) lhs = (lhs <= parse_add(depth + 1)) ? 1.0f : 0.0f;
            else if (match(">=")) lhs = (lhs >= parse_add(depth + 1)) ? 1.0f : 0.0f;
            else if (match_op1('<', '=')) lhs = (lhs < parse_add(depth + 1)) ? 1.0f : 0.0f;
            else if (match_op1('>', '=')) lhs = (lhs > parse_add(depth + 1)) ? 1.0f : 0.0f;
            else break;
        }
        return lhs;
    }

    float parse_add(int depth) {
        if (depth > kMaxDepth) return 0.0f;
        float lhs = parse_mul(depth + 1);
        for (;;) {
            if (match("+")) lhs += parse_mul(depth + 1);
            else if (match("-")) lhs -= parse_mul(depth + 1);
            else break;
        }
        return finite_or_zero(lhs);
    }

    float parse_mul(int depth) {
        if (depth > kMaxDepth) return 0.0f;
        float lhs = parse_unary(depth + 1);
        for (;;) {
            if (match("*")) lhs *= parse_unary(depth + 1);
            else if (match("/")) {
                float rhs = parse_unary(depth + 1);
                lhs = (std::fabs(rhs) > 1e-8f) ? (lhs / rhs) : 0.0f;
            } else if (match("%")) {
                float rhs = parse_unary(depth + 1);
                lhs = (std::fabs(rhs) > 1e-8f) ? std::fmod(lhs, rhs) : 0.0f;
            } else break;
        }
        return finite_or_zero(lhs);
    }

    float parse_unary(int depth) {
        if (depth > kMaxDepth) return 0.0f;
        if (match("!")) return (parse_unary(depth + 1) == 0.0f) ? 1.0f : 0.0f;
        if (match("-")) return -parse_unary(depth + 1);
        if (match("+")) return parse_unary(depth + 1);
        return parse_primary(depth + 1);
    }

    float call_func(const std::string& fn, const std::vector<float>& a) {
        auto arg = [&a](size_t idx, float def = 0.0f) -> float {
            return (idx < a.size()) ? a[idx] : def;
        };
        if (fn == "sin") return std::sin(arg(0));
        if (fn == "cos") return std::cos(arg(0));
        if (fn == "tan") return std::tan(arg(0));
        if (fn == "asin") return std::asin(std::clamp(arg(0), -1.0f, 1.0f));
        if (fn == "acos") return std::acos(std::clamp(arg(0), -1.0f, 1.0f));
        if (fn == "atan") return std::atan(arg(0));
        if (fn == "atan2") return std::atan2(arg(0), arg(1));
        if (fn == "abs") return std::fabs(arg(0));
        if (fn == "sqrt") return (arg(0) > 0.0f) ? std::sqrt(arg(0)) : 0.0f;
        if (fn == "pow") return std::pow(std::max(arg(0), 0.0f), arg(1));
        if (fn == "exp") return std::exp(std::clamp(arg(0), -40.0f, 40.0f));
        if (fn == "exp2") return std::exp2(std::clamp(arg(0), -40.0f, 40.0f));
        if (fn == "log") return (arg(0) > 1e-8f) ? std::log(arg(0)) : 0.0f;
        if (fn == "log2") return (arg(0) > 1e-8f) ? std::log2(arg(0)) : 0.0f;
        if (fn == "floor") return std::floor(arg(0));
        if (fn == "ceil") return std::ceil(arg(0));
        if (fn == "round") return std::round(arg(0));
        if (fn == "frac" || fn == "fract") return arg(0) - std::floor(arg(0));
        if (fn == "fmod" || fn == "mod") {
            float d = arg(1, 1.0f);
            return (std::fabs(d) > 1e-8f) ? std::fmod(arg(0), d) : 0.0f;
        }
        if (fn == "min") {
            float v = arg(0);
            for (size_t i = 1; i < a.size(); ++i) v = std::min(v, a[i]);
            return v;
        }
        if (fn == "max") {
            float v = arg(0);
            for (size_t i = 1; i < a.size(); ++i) v = std::max(v, a[i]);
            return v;
        }
        if (fn == "clamp") {
            float lo = arg(1, 0.0f);
            float hi = arg(2, 1.0f);
            return (lo <= hi) ? std::clamp(arg(0), lo, hi) : std::clamp(arg(0), hi, lo);
        }
        if (fn == "mix" || fn == "lerp") return arg(0) + (arg(1) - arg(0)) * arg(2);
        if (fn == "sign") return (arg(0) > 0.0f) ? 1.0f : ((arg(0) < 0.0f) ? -1.0f : 0.0f);
        if (fn == "step") return (arg(1) >= arg(0)) ? 1.0f : 0.0f;
        if (fn == "smoothstep") {
            float e0 = arg(0), e1 = arg(1), x = arg(2);
            float denom = e1 - e0;
            if (std::fabs(denom) < 1e-8f) return (x >= e1) ? 1.0f : 0.0f;
            float t = std::clamp((x - e0) / denom, 0.0f, 1.0f);
            return t * t * (3.0f - 2.0f * t);
        }
        if (fn == "radians" || fn == "torad") return arg(0) * kDegToRad;
        if (fn == "degrees" || fn == "todeg") return arg(0) * kRadToDeg;
        if (fn == "if") {
            // Supports OptiFine/Iris if(cond1, val1, [cond2, val2, ...], fallback)
            for (size_t i = 0; i + 1 < a.size(); i += 2) {
                if (a[i] != 0.0f) return a[i + 1];
            }
            return (a.size() % 2 == 1) ? a.back() : 0.0f;
        }
        if (fn == "equals") return (std::fabs(arg(0) - arg(1)) <= std::fabs(arg(2, 1e-5f))) ? 1.0f : 0.0f;
        if (fn == "between") return (arg(0) >= arg(1) && arg(0) <= arg(2)) ? 1.0f : 0.0f;
        if (fn == "smooth") {
            float target = arg(0);
            float fade_up = std::max(arg(1, 0.0f), 0.0f);
            float fade_dn = std::max(arg(2, fade_up), 0.0f);
            if (!smooth_state_ || smooth_key_.empty()) return target;
            auto it = smooth_state_->find(smooth_key_);
            if (it == smooth_state_->end()) {
                (*smooth_state_)[smooth_key_] = target;
                return target;
            }
            float cur = it->second;
            float hl = (target > cur) ? fade_up : fade_dn;
            if (hl <= 1e-5f) {
                it->second = target;
                return target;
            }
            float alpha = 1.0f - std::exp2(-std::max(dt_, 0.0f) / hl);
            cur += (target - cur) * std::clamp(alpha, 0.0f, 1.0f);
            it->second = cur;
            return cur;
        }
        return 0.0f;
    }

    float parse_primary(int depth) {
        if (depth > kMaxDepth) return 0.0f;
        skip_ws();
        if (i_ >= s_.size()) return 0.0f;

        if (match("(")) {
            float v = parse_ternary(depth + 1);
            match(")");
            return v;
        }

        if (std::isdigit(static_cast<unsigned char>(s_[i_])) || s_[i_] == '.') {
            const char* start = s_.c_str() + i_;
            char* end = nullptr;
            double v = std::strtod(start, &end);
            if (end && end > start) {
                i_ = static_cast<size_t>(end - s_.c_str());
                while (i_ < s_.size() && (s_[i_] == 'f' || s_[i_] == 'F' || s_[i_] == 'u' || s_[i_] == 'U')) {
                    ++i_;
                }
                return finite_or_zero(static_cast<float>(v));
            }
            return 0.0f;
        }

        if (is_id_start(static_cast<unsigned char>(s_[i_]))) {
            size_t start = i_;
            while (i_ < s_.size() && is_id_char(static_cast<unsigned char>(s_[i_]))) ++i_;
            std::string ident = s_.substr(start, i_ - start);
            if (match("(")) {
                std::vector<float> args;
                skip_ws();
                if (!match(")")) {
                    for (;;) {
                        args.push_back(parse_ternary(depth + 1));
                        if (match(",")) continue;
                        match(")");
                        break;
                    }
                }
                return finite_or_zero(call_func(ident, args));
            }
            if (ident == "true") return 1.0f;
            if (ident == "false") return 0.0f;
            if (ident == "pi" || ident == "PI") return kPi;
            auto it = env_.find(ident);
            if (it != env_.end()) return finite_or_zero(it->second);
            // Map dotted component lookups like cameraPosition.y -> cameraPositionY
            size_t dot = ident.find('.');
            if (dot != std::string::npos && dot + 2 == ident.size()) {
                char c = static_cast<char>(std::toupper(static_cast<unsigned char>(ident.back())));
                std::string flat = ident.substr(0, dot) + c;
                auto fit = env_.find(flat);
                if (fit != env_.end()) return finite_or_zero(fit->second);
            }
            return 0.0f;
        }
        return 0.0f;
    }

    const std::string& s_;
    const std::map<std::string, float>& env_;
    std::map<std::string, float>* smooth_state_;
    const std::string& smooth_key_;
    float dt_;
    size_t i_ = 0;
};

} // namespace

float evaluate_iris_expr(const std::string& expr,
                         const std::map<std::string, float>& env,
                         std::map<std::string, float>* smooth_state,
                         const std::string& smooth_key,
                         float dt_seconds) {
    if (expr.empty()) return 0.0f;
    ExprEvaluator ev(expr, env, smooth_state, smooth_key, dt_seconds);
    return ev.parse();
}

void IrisExpressionStore::clear() {
    decls_.clear();
    smooth_state_.clear();
}

void IrisExpressionStore::load_from_properties(const ShaderOptionStore& props) {
    clear();
    for (const auto& kv : props.entries()) {
        const std::string& key = kv.first;
        const std::string& expr = kv.second;
        bool is_var = false;
        std::string rest;
        if (key.compare(0, 8, "uniform.") == 0) {
            rest = key.substr(8);
            is_var = false;
        } else if (key.compare(0, 9, "variable.") == 0) {
            rest = key.substr(9);
            is_var = true;
        } else {
            continue;
        }
        size_t dot = rest.find('.');
        if (dot == std::string::npos || dot == 0 || dot + 1 >= rest.size()) continue;
        std::string type = rest.substr(0, dot);
        if (type != "float" && type != "int" && type != "bool") continue;
        CustomUniformDecl d;
        d.type = std::move(type);
        d.name = rest.substr(dot + 1);
        d.expr = expr;
        d.is_variable = is_var;
        decls_.push_back(std::move(d));
    }
}

void IrisExpressionStore::evaluate_all(std::map<std::string, float>& in_out_values, float dt_seconds) {
    if (decls_.empty()) return;
    // Run variables before uniforms, two passes so forward references settle cleanly.
    for (int pass = 0; pass < 2; ++pass) {
        for (const auto& d : decls_) {
            if ((pass == 0) != d.is_variable) continue;
            float val = evaluate_iris_expr(d.expr, in_out_values, &smooth_state_, d.name, dt_seconds);
            if (d.type == "bool") val = (val != 0.0f) ? 1.0f : 0.0f;
            else if (d.type == "int") val = std::round(val);
            in_out_values[d.name] = val;
        }
    }
}

} // namespace metalrtx_iris
