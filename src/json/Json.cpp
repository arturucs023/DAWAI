#include "Json.hpp"
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace daw::json {
namespace {

void appendUtf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) out.push_back(static_cast<char>(cp));
    else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

struct Parser {
    const std::string& s;
    size_t i = 0;
    std::string error;
    size_t errorPos = 0;
    static constexpr int kMaxDepth = 200;

    explicit Parser(const std::string& text) : s(text) {}
    bool fail(const char* msg) { error = msg; errorPos = i; return false; }
    void skipWs() { while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) ++i; }
    char peek() const { return i < s.size() ? s[i] : '\0'; }

    bool consumeLit(const char* lit) {
        size_t n = 0; while (lit[n]) ++n;
        if (s.compare(i, n, lit) == 0) { i += n; return true; }
        return false;
    }

    bool parseHex4(uint32_t& out) {
        if (i + 4 > s.size()) return fail("unicode escape truncado");
        out = 0;
        for (int k = 0; k < 4; ++k) {
            char c = s[i++];
            out <<= 4;
            if (c >= '0' && c <= '9') out |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') out |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') out |= static_cast<uint32_t>(c - 'A' + 10);
            else return fail("hex inválido en \\u");
        }
        return true;
    }

    bool parseStringRaw(std::string& out) {
        if (peek() != '"') return fail("se esperaba \"");
        ++i;
        while (true) {
            if (i >= s.size()) return fail("string sin cerrar");
            char c = s[i++];
            if (c == '"') return true;
            if (static_cast<unsigned char>(c) < 0x20) return fail("carácter de control en string");
            if (c != '\\') { out.push_back(c); continue; }
            if (i >= s.size()) return fail("escape truncado");
            char e = s[i++];
            switch (e) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    uint32_t cp = 0;
                    if (!parseHex4(cp)) return false;
                    if (cp >= 0xD800 && cp <= 0xDBFF) {
                        if (i + 1 >= s.size() || s[i] != '\\' || s[i + 1] != 'u') return fail("par surrogado incompleto");
                        i += 2;
                        uint32_t lo = 0;
                        if (!parseHex4(lo)) return false;
                        if (lo < 0xDC00 || lo > 0xDFFF) return fail("surrogado bajo inválido");
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                        return fail("surrogado bajo suelto");
                    }
                    appendUtf8(out, cp);
                    break;
                }
                default: return fail("escape inválido");
            }
        }
    }

    bool parseValue(Value& out, int depth) {
        if (depth > kMaxDepth) return fail("profundidad excesiva");
        skipWs();
        char c = peek();
        if (c == '{') {
            ++i; skipWs();
            Value obj = Value::object();
            if (peek() == '}') { ++i; out = std::move(obj); return true; }
            while (true) {
                skipWs();
                std::string key;
                if (!parseStringRaw(key)) return false;
                skipWs();
                if (peek() != ':') return fail("se esperaba ':'");
                ++i;
                Value v;
                if (!parseValue(v, depth + 1)) return false;
                obj.asObjectMut().emplace_back(std::move(key), std::move(v));
                skipWs();
                if (peek() == ',') { ++i; continue; }
                if (peek() == '}') { ++i; break; }
                return fail("se esperaba ',' o '}' en objeto");
            }
            out = std::move(obj);
            return true;
        }
        if (c == '[') {
            ++i; skipWs();
            Value arr = Value::array();
            if (peek() == ']') { ++i; out = std::move(arr); return true; }
            while (true) {
                Value v;
                if (!parseValue(v, depth + 1)) return false;
                arr.asArrayMut().push_back(std::move(v));
                skipWs();
                if (peek() == ',') { ++i; continue; }
                if (peek() == ']') { ++i; break; }
                return fail("se esperaba ',' o ']' en array");
            }
            out = std::move(arr);
            return true;
        }
        if (c == '"') {
            std::string str;
            if (!parseStringRaw(str)) return false;
            out = Value::str(std::move(str));
            return true;
        }
        if (c == 't') { if (!consumeLit("true")) return fail("literal inválido"); out = Value::boolean(true); return true; }
        if (c == 'f') { if (!consumeLit("false")) return fail("literal inválido"); out = Value::boolean(false); return true; }
        if (c == 'n') { if (!consumeLit("null")) return fail("literal inválido"); out = Value::null(); return true; }
        if (c == '-' || (c >= '0' && c <= '9')) {
            size_t start = i;
            bool isFloat = false;
            if (peek() == '-') ++i;
            if (peek() == '0') ++i;
            else if (peek() >= '1' && peek() <= '9') { while (peek() >= '0' && peek() <= '9') ++i; }
            else return fail("número inválido");
            if (peek() == '.') {
                isFloat = true; ++i;
                if (!(peek() >= '0' && peek() <= '9')) return fail("dígitos esperados tras '.'");
                while (peek() >= '0' && peek() <= '9') ++i;
            }
            if (peek() == 'e' || peek() == 'E') {
                isFloat = true; ++i;
                if (peek() == '+' || peek() == '-') ++i;
                if (!(peek() >= '0' && peek() <= '9')) return fail("dígitos esperados en exponente");
                while (peek() >= '0' && peek() <= '9') ++i;
            }
            std::string tok = s.substr(start, i - start);
            if (!isFloat) {
                char* end = nullptr;
                long long v = std::strtoll(tok.c_str(), &end, 10);
                if (end && *end == '\0') { out = Value::integer(v); return true; }
            }
            out = Value::number(std::strtod(tok.c_str(), nullptr));
            return true;
        }
        return fail("valor JSON inesperado");
    }
};

void writeStringTo(const std::string& s, std::string& out) {
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) { char buf[8]; std::snprintf(buf, sizeof(buf), "\\u%04x", c); out += buf; }
                else out.push_back(static_cast<char>(c));
        }
    }
    out.push_back('"');
}

void writeTo(const Value& v, std::string& out, bool pretty, int indent) {
    auto pad = [&](int n) { if (pretty) out.append(static_cast<size_t>(n) * 2, ' '); };
    switch (v.type()) {
        case Value::Type::Null: out += "null"; break;
        case Value::Type::Bool: out += v.asBool() ? "true" : "false"; break;
        case Value::Type::Int: out += std::to_string(v.asInt()); break;
        case Value::Type::Double: {
            double d = v.asDouble();
            if (!std::isfinite(d)) { out += "null"; break; }
            if (d == static_cast<double>(static_cast<int64_t>(d)) && std::fabs(d) < 9.0e15) {
                out += std::to_string(static_cast<int64_t>(d)); out += ".0";
            } else {
                char buf[40];
                std::snprintf(buf, sizeof(buf), "%.17g", d);
                out += buf;
            }
            break;
        }
        case Value::Type::String: writeStringTo(v.asString(), out); break;
        case Value::Type::Array: {
            const auto& a = v.asArray();
            out.push_back('[');
            for (size_t k = 0; k < a.size(); ++k) {
                if (k) out.push_back(',');
                if (pretty) { out.push_back('\n'); pad(indent + 1); }
                writeTo(a[k], out, pretty, indent + 1);
            }
            if (pretty && !a.empty()) { out.push_back('\n'); pad(indent); }
            out.push_back(']');
            break;
        }
        case Value::Type::Object: {
            const auto& o = v.asObject();
            out.push_back('{');
            for (size_t k = 0; k < o.size(); ++k) {
                if (k) out.push_back(',');
                if (pretty) { out.push_back('\n'); pad(indent + 1); }
                writeStringTo(o[k].first, out);
                out += pretty ? ": " : ":";
                writeTo(o[k].second, out, pretty, indent + 1);
            }
            if (pretty && !o.empty()) { out.push_back('\n'); pad(indent); }
            out.push_back('}');
            break;
        }
    }
}

} // namespace

ParseResult parse(const std::string& text) {
    ParseResult r;
    Parser p(text);
    Value v;
    if (!p.parseValue(v, 0)) { r.error = p.error; r.errorPos = p.errorPos; return r; }
    p.skipWs();
    if (p.i != text.size()) { r.error = "contenido tras el valor JSON"; r.errorPos = p.i; return r; }
    r.value = std::move(v);
    return r;
}

std::string stringify(const Value& v, bool pretty) {
    std::string out;
    writeTo(v, out, pretty, 0);
    return out;
}

std::string escapeString(const std::string& s) {
    std::string out;
    writeStringTo(s, out);
    return out;
}

} // namespace daw::json
