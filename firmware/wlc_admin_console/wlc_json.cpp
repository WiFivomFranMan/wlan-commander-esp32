/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

#include "wlc_json.h"

#include <cctype>
#include <cstdlib>
#include <limits>

namespace wlc {

namespace {

constexpr int kMaxJsonDepth = 16;

class JsonParser {
 public:
  explicit JsonParser(const std::string& s) : s_(s) {}

  bool parse_root(JsonValue& out) {
    skip_ws();
    if (!parse_value(out, 0)) return false;
    skip_ws();
    return pos_ == s_.size();
  }

 private:
  const std::string& s_;
  size_t pos_ = 0;

  void skip_ws() {
    while (pos_ < s_.size()) {
      char c = s_[pos_];
      if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
        ++pos_;
      } else {
        break;
      }
    }
  }

  bool parse_value(JsonValue& out, int depth) {
    if (depth > kMaxJsonDepth) return false;
    skip_ws();
    if (pos_ >= s_.size()) return false;
    char c = s_[pos_];
    if (c == '{') return parse_object(out, depth + 1);
    if (c == '[') return parse_array(out, depth + 1);
    if (c == '"') {
      std::string str;
      if (!parse_string(str)) return false;
      out = JsonValue::make_string(str);
      return true;
    }
    if (c == 't' && s_.compare(pos_, 4, "true") == 0) {
      pos_ += 4;
      out = JsonValue::make_bool(true);
      return true;
    }
    if (c == 'f' && s_.compare(pos_, 5, "false") == 0) {
      pos_ += 5;
      out = JsonValue::make_bool(false);
      return true;
    }
    if (c == 'n' && s_.compare(pos_, 4, "null") == 0) {
      pos_ += 4;
      out = JsonValue::make_null();
      return true;
    }
    if (c == '-' || (c >= '0' && c <= '9')) {
      return parse_number(out);
    }
    return false;
  }

  bool parse_string(std::string& out) {
    if (pos_ >= s_.size() || s_[pos_] != '"') return false;
    ++pos_;
    out.clear();
    while (pos_ < s_.size()) {
      char c = s_[pos_++];
      if (c == '"') return true;
      if (static_cast<unsigned char>(c) < 0x20) return false;
      if (c == '\\') {
        if (pos_ >= s_.size()) return false;
        char esc = s_[pos_++];
        switch (esc) {
          case '"': out.push_back('"'); break;
          case '\\': out.push_back('\\'); break;
          case '/': out.push_back('/'); break;
          case 'b': out.push_back('\b'); break;
          case 'f': out.push_back('\f'); break;
          case 'n': out.push_back('\n'); break;
          case 'r': out.push_back('\r'); break;
          case 't': out.push_back('\t'); break;
          case 'u': {
            if (pos_ + 4 > s_.size()) return false;
            uint32_t cp = 0;
            for (int i = 0; i < 4; ++i) {
              char h = s_[pos_++];
              cp <<= 4;
              if (h >= '0' && h <= '9') cp |= static_cast<uint32_t>(h - '0');
              else if (h >= 'a' && h <= 'f') cp |= static_cast<uint32_t>(h - 'a' + 10);
              else if (h >= 'A' && h <= 'F') cp |= static_cast<uint32_t>(h - 'A' + 10);
              else return false;
            }
            if (cp < 0x80) {
              out.push_back(static_cast<char>(cp));
            } else if (cp < 0x800) {
              out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
              out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            } else {
              out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
              out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
              out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            }
            break;
          }
          default: return false;
        }
      } else {
        out.push_back(c);
      }
    }
    return false;
  }

  bool parse_number(JsonValue& out) {
    size_t start = pos_;
    if (s_[pos_] == '-') ++pos_;
    if (pos_ >= s_.size() || !std::isdigit(static_cast<unsigned char>(s_[pos_]))) return false;
    while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
    if (pos_ < s_.size() && (s_[pos_] == '.' || s_[pos_] == 'e' || s_[pos_] == 'E')) {
      // Truncate float representation safely as integer if ever passed
      if (s_[pos_] == '.') {
        ++pos_;
        while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
      }
      if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
        ++pos_;
        if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) ++pos_;
        while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
      }
    }
    std::string num_str = s_.substr(start, pos_ - start);
    char* endp = nullptr;
    long long v = std::strtoll(num_str.c_str(), &endp, 10);
    out = JsonValue::make_int(static_cast<int64_t>(v));
    return true;
  }

  bool parse_array(JsonValue& out, int depth) {
    if (pos_ >= s_.size() || s_[pos_] != '[') return false;
    ++pos_;
    out = JsonValue::make_array();
    skip_ws();
    if (pos_ < s_.size() && s_[pos_] == ']') {
      ++pos_;
      return true;
    }
    while (pos_ < s_.size()) {
      JsonValue elem;
      if (!parse_value(elem, depth)) return false;
      out.arr_val.push_back(std::move(elem));
      if (out.arr_val.size() > 256) return false;
      skip_ws();
      if (pos_ >= s_.size()) return false;
      if (s_[pos_] == ']') {
        ++pos_;
        return true;
      }
      if (s_[pos_] != ',') return false;
      ++pos_;
    }
    return false;
  }

  bool parse_object(JsonValue& out, int depth) {
    if (pos_ >= s_.size() || s_[pos_] != '{') return false;
    ++pos_;
    out = JsonValue::make_object();
    skip_ws();
    if (pos_ < s_.size() && s_[pos_] == '}') {
      ++pos_;
      return true;
    }
    while (pos_ < s_.size()) {
      skip_ws();
      std::string key;
      if (!parse_string(key)) return false;
      skip_ws();
      if (pos_ >= s_.size() || s_[pos_] != ':') return false;
      ++pos_;
      JsonValue val;
      if (!parse_value(val, depth)) return false;
      out.obj_val[std::move(key)] = std::move(val);
      if (out.obj_val.size() > 256) return false;
      skip_ws();
      if (pos_ >= s_.size()) return false;
      if (s_[pos_] == '}') {
        ++pos_;
        return true;
      }
      if (s_[pos_] != ',') return false;
      ++pos_;
    }
    return false;
  }
};

}  // namespace

std::string json_escape(const std::string& s) {
  std::string out;
  out.reserve(s.size() + 8);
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
        if (c < 0x20) {
          char buf[8];
          snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned int>(c));
          out += buf;
        } else {
          out.push_back(static_cast<char>(c));
        }
        break;
    }
  }
  return out;
}

const JsonValue* JsonValue::get(const std::string& key) const {
  if (type != Type::Object) return nullptr;
  auto it = obj_val.find(key);
  if (it == obj_val.end()) return nullptr;
  return &it->second;
}

std::string JsonValue::get_string(const std::string& key, const std::string& def) const {
  const JsonValue* v = get(key);
  if (!v || !v->is_string()) return def;
  return v->str_val;
}

int64_t JsonValue::get_int(const std::string& key, int64_t def) const {
  const JsonValue* v = get(key);
  if (!v || !v->is_int()) return def;
  return v->int_val;
}

bool JsonValue::get_bool(const std::string& key, bool def) const {
  const JsonValue* v = get(key);
  if (!v || !v->is_bool()) return def;
  return v->bool_val;
}

std::string JsonValue::dump() const {
  switch (type) {
    case Type::Null: return "null";
    case Type::Bool: return bool_val ? "true" : "false";
    case Type::Int: return std::to_string(int_val);
    case Type::String: return "\"" + json_escape(str_val) + "\"";
    case Type::Array: {
      std::string out = "[";
      for (size_t i = 0; i < arr_val.size(); ++i) {
        if (i > 0) out.push_back(',');
        out += arr_val[i].dump();
      }
      out.push_back(']');
      return out;
    }
    case Type::Object: {
      std::string out = "{";
      bool first = true;
      for (const auto& kv : obj_val) {
        if (!first) out.push_back(',');
        first = false;
        out.push_back('"');
        out += json_escape(kv.first);
        out += "\":";
        out += kv.second.dump();
      }
      out.push_back('}');
      return out;
    }
  }
  return "null";
}

bool JsonValue::parse(const std::string& text, JsonValue& out, size_t max_bytes) {
  if (text.size() > max_bytes) return false;
  JsonParser parser(text);
  return parser.parse_root(out);
}

}  // namespace wlc
