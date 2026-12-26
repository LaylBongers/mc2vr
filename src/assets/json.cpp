#include "assets/json.hpp"

#include <charconv>

#include "assets/common.hpp"

namespace mc2vr::assets::json {

const Value *Value::get(std::string_view key) const
{
    if (kind != Kind::Object)
        return nullptr;
    const Value *found = nullptr;
    for (const auto &[k, v] : obj)
        if (k == key)
            found = &v;   // the last duplicate wins, as json.loads
    return found;
}

const Value &Value::operator[](std::string_view key) const
{
    if (const Value *v = get(key))
        return *v;
    throw ValueError("glTF: no key " + std::string(key));
}

const Value &Value::operator[](std::size_t i) const
{
    if (kind != Kind::Array || i >= arr.size())
        throw ValueError("glTF: index " + std::to_string(i) + " out of range");
    return arr[i];
}

double Value::number() const
{
    switch (kind) {
    case Kind::Int: return double(i);
    case Kind::Float: return f;
    case Kind::Bool: return b ? 1.0 : 0.0;
    default: throw ValueError("glTF: a number expected");
    }
}

long long Value::integer() const
{
    if (kind == Kind::Int)
        return i;
    if (kind == Kind::Bool)
        return b;
    throw ValueError("glTF: an integer expected");
}

const std::string &Value::str() const
{
    if (kind != Kind::String)
        throw ValueError("glTF: a string expected");
    return s;
}

namespace {

struct Parser {
    std::string_view t;
    std::size_t p = 0;

    [[noreturn]] void fail(const char *what) { throw ValueError(std::string("glTF JSON: ") + what + " at " + std::to_string(p)); }
    void ws()
    {
        while (p < t.size() && (t[p] == ' ' || t[p] == '\t' || t[p] == '\n' || t[p] == '\r'))
            p++;
    }
    bool lit(std::string_view s)
    {
        if (t.substr(p, s.size()) == s) {
            p += s.size();
            return true;
        }
        return false;
    }
    static void utf8(std::string &out, std::uint32_t c)
    {
        if (c < 0x80) {
            out.push_back(char(c));
        } else if (c < 0x800) {
            out.push_back(char(0xC0 | (c >> 6)));
            out.push_back(char(0x80 | (c & 0x3F)));
        } else if (c < 0x10000) {
            out.push_back(char(0xE0 | (c >> 12)));
            out.push_back(char(0x80 | ((c >> 6) & 0x3F)));
            out.push_back(char(0x80 | (c & 0x3F)));
        } else {
            out.push_back(char(0xF0 | (c >> 18)));
            out.push_back(char(0x80 | ((c >> 12) & 0x3F)));
            out.push_back(char(0x80 | ((c >> 6) & 0x3F)));
            out.push_back(char(0x80 | (c & 0x3F)));
        }
    }
    std::uint32_t hex4()
    {
        if (p + 4 > t.size())
            fail("bad \\u escape");
        std::uint32_t v = 0;
        auto r = std::from_chars(t.data() + p, t.data() + p + 4, v, 16);
        if (r.ptr != t.data() + p + 4)
            fail("bad \\u escape");
        p += 4;
        return v;
    }
    std::string string()
    {
        if (t[p] != '"')
            fail("string expected");
        p++;
        std::string out;
        while (true) {
            if (p >= t.size())
                fail("unterminated string");
            char c = t[p++];
            if (c == '"')
                return out;
            if (c != '\\') {
                out.push_back(c);
                continue;
            }
            if (p >= t.size())
                fail("bad escape");
            char e = t[p++];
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
                std::uint32_t c1 = hex4();
                if (c1 >= 0xD800 && c1 < 0xDC00 && t.substr(p, 2) == "\\u") {
                    std::size_t save = p;
                    p += 2;
                    std::uint32_t c2 = hex4();
                    if (c2 >= 0xDC00 && c2 < 0xE000)
                        c1 = 0x10000 + ((c1 - 0xD800) << 10) + (c2 - 0xDC00);
                    else
                        p = save;
                }
                utf8(out, c1);
                break;
            }
            default: fail("bad escape");
            }
        }
    }
    Value value()
    {
        ws();
        if (p >= t.size())
            fail("value expected");
        Value v;
        char c = t[p];
        if (c == '{') {
            p++;
            v.kind = Value::Kind::Object;
            ws();
            if (p < t.size() && t[p] == '}') {
                p++;
                return v;
            }
            while (true) {
                ws();
                std::string k = string();
                ws();
                if (p >= t.size() || t[p] != ':')
                    fail("':' expected");
                p++;
                Value x = value();
                v.obj.emplace_back(std::move(k), std::move(x));
                ws();
                if (p < t.size() && t[p] == ',') {
                    p++;
                    continue;
                }
                if (p < t.size() && t[p] == '}') {
                    p++;
                    return v;
                }
                fail("',' or '}' expected");
            }
        }
        if (c == '[') {
            p++;
            v.kind = Value::Kind::Array;
            ws();
            if (p < t.size() && t[p] == ']') {
                p++;
                return v;
            }
            while (true) {
                v.arr.push_back(value());
                ws();
                if (p < t.size() && t[p] == ',') {
                    p++;
                    continue;
                }
                if (p < t.size() && t[p] == ']') {
                    p++;
                    return v;
                }
                fail("',' or ']' expected");
            }
        }
        if (c == '"') {
            v.kind = Value::Kind::String;
            v.s = string();
            return v;
        }
        if (lit("true")) {
            v.kind = Value::Kind::Bool;
            v.b = true;
            return v;
        }
        if (lit("false")) {
            v.kind = Value::Kind::Bool;
            return v;
        }
        if (lit("null"))
            return v;
        // number
        std::size_t s = p;
        bool is_float = false;
        if (p < t.size() && t[p] == '-')
            p++;
        while (p < t.size() && (std::isdigit(static_cast<unsigned char>(t[p])) || t[p] == '.' || t[p] == 'e' ||
                                t[p] == 'E' || t[p] == '+' || t[p] == '-')) {
            if (t[p] == '.' || t[p] == 'e' || t[p] == 'E')
                is_float = true;
            p++;
        }
        if (s == p)
            fail("unexpected character");
        const char *b = t.data() + s, *e = t.data() + p;
        if (is_float) {
            v.kind = Value::Kind::Float;
            auto r = std::from_chars(b, e, v.f);
            if (r.ptr != e)
                fail("bad number");
        } else {
            v.kind = Value::Kind::Int;
            auto r = std::from_chars(b, e, v.i);
            if (r.ptr != e) {   // beyond 64 bits: as a float (Python ints are unbounded)
                v.kind = Value::Kind::Float;
                std::from_chars(b, e, v.f);
            }
        }
        return v;
    }
};

}  // namespace

Value parse(std::string_view text)
{
    Parser ps{text};
    Value v = ps.value();
    ps.ws();
    if (ps.p != text.size())
        ps.fail("trailing data");
    return v;
}

}  // namespace mc2vr::assets::json
