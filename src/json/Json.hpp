#pragma once
// DOM JSON mínimo sin dependencias: parseo estricto y escritura determinista.
// Lo usan el formato de proyecto, la API local y el servidor MCP.
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace daw::json {

class Value {
public:
    enum class Type { Null, Bool, Int, Double, String, Array, Object };
    using ArrayT = std::vector<Value>;
    using ObjectT = std::vector<std::pair<std::string, Value>>; // orden de inserción

    Value() = default;
    static Value null() { return Value{}; }
    static Value boolean(bool b) { Value v; v.type_ = Type::Bool; v.bool_ = b; return v; }
    static Value integer(int64_t i) { Value v; v.type_ = Type::Int; v.int_ = i; v.dbl_ = static_cast<double>(i); return v; }
    static Value number(double d) { Value v; v.type_ = Type::Double; v.dbl_ = d; return v; }
    static Value str(std::string s) { Value v; v.type_ = Type::String; v.str_ = std::move(s); return v; }
    static Value array(ArrayT a = {}) { Value v; v.type_ = Type::Array; v.arr_ = std::move(a); return v; }
    static Value object(ObjectT o = {}) { Value v; v.type_ = Type::Object; v.obj_ = std::move(o); return v; }

    Type type() const { return type_; }
    bool isNull() const { return type_ == Type::Null; }
    bool isBool() const { return type_ == Type::Bool; }
    bool isNumber() const { return type_ == Type::Int || type_ == Type::Double; }
    bool isString() const { return type_ == Type::String; }
    bool isArray() const { return type_ == Type::Array; }
    bool isObject() const { return type_ == Type::Object; }

    bool asBool(bool dflt = false) const { return type_ == Type::Bool ? bool_ : dflt; }
    int64_t asInt(int64_t dflt = 0) const {
        if (type_ == Type::Int) return int_;
        if (type_ == Type::Double) return static_cast<int64_t>(dbl_);
        return dflt;
    }
    double asDouble(double dflt = 0.0) const {
        if (type_ == Type::Int) return static_cast<double>(int_);
        if (type_ == Type::Double) return dbl_;
        return dflt;
    }
    const std::string& asString() const { static const std::string kEmpty; return type_ == Type::String ? str_ : kEmpty; }
    const ArrayT& asArray() const { static const ArrayT kEmpty; return type_ == Type::Array ? arr_ : kEmpty; }
    ArrayT& asArrayMut() { return arr_; }
    const ObjectT& asObject() const { static const ObjectT kEmpty; return type_ == Type::Object ? obj_ : kEmpty; }
    ObjectT& asObjectMut() { return obj_; }

    const Value* find(const std::string& key) const {
        if (type_ != Type::Object) return nullptr;
        for (const auto& kv : obj_) if (kv.first == key) return &kv.second;
        return nullptr;
    }
    Value* findMut(const std::string& key) {
        if (type_ != Type::Object) return nullptr;
        for (auto& kv : obj_) if (kv.first == key) return &kv.second;
        return nullptr;
    }
    bool has(const std::string& key) const { return find(key) != nullptr; }
    // Inserta o reemplaza conservando la posición si ya existía.
    void set(const std::string& key, Value v) {
        if (type_ != Type::Object) { type_ = Type::Object; obj_.clear(); }
        for (auto& kv : obj_) if (kv.first == key) { kv.second = std::move(v); return; }
        obj_.emplace_back(key, std::move(v));
    }
    void push(Value v) {
        if (type_ != Type::Array) { type_ = Type::Array; arr_.clear(); }
        arr_.push_back(std::move(v));
    }

private:
    Type type_ = Type::Null;
    bool bool_ = false;
    int64_t int_ = 0;
    double dbl_ = 0.0;
    std::string str_;
    ArrayT arr_;
    ObjectT obj_;
};

struct ParseResult {
    std::optional<Value> value;
    std::string error;      // vacío si ok
    size_t errorPos = 0;
};

ParseResult parse(const std::string& text);
std::string stringify(const Value& v, bool pretty = false);
std::string escapeString(const std::string& s); // incluye comillas

} // namespace daw::json
