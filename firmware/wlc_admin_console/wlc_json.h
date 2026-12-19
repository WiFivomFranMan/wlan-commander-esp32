/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace wlc {

struct JsonValue {
  enum class Type { Null, Bool, Int, String, Array, Object };

  Type type = Type::Null;
  bool bool_val = false;
  int64_t int_val = 0;
  std::string str_val;
  std::vector<JsonValue> arr_val;
  std::map<std::string, JsonValue> obj_val;

  static JsonValue make_null() { return JsonValue{}; }
  static JsonValue make_bool(bool v) {
    JsonValue j;
    j.type = Type::Bool;
    j.bool_val = v;
    return j;
  }
  static JsonValue make_int(int64_t v) {
    JsonValue j;
    j.type = Type::Int;
    j.int_val = v;
    return j;
  }
  static JsonValue make_string(const std::string& s) {
    JsonValue j;
    j.type = Type::String;
    j.str_val = s;
    return j;
  }
  static JsonValue make_array() {
    JsonValue j;
    j.type = Type::Array;
    return j;
  }
  static JsonValue make_object() {
    JsonValue j;
    j.type = Type::Object;
    return j;
  }

  bool is_null() const { return type == Type::Null; }
  bool is_bool() const { return type == Type::Bool; }
  bool is_int() const { return type == Type::Int; }
  bool is_string() const { return type == Type::String; }
  bool is_array() const { return type == Type::Array; }
  bool is_object() const { return type == Type::Object; }

  const JsonValue* get(const std::string& key) const;
  std::string get_string(const std::string& key, const std::string& def = "") const;
  int64_t get_int(const std::string& key, int64_t def = 0) const;
  bool get_bool(const std::string& key, bool def = false) const;

  void set(const std::string& key, JsonValue v) {
    type = Type::Object;
    obj_val[key] = std::move(v);
  }
  void push(JsonValue v) {
    type = Type::Array;
    arr_val.push_back(std::move(v));
  }

  std::string dump() const;
  static bool parse(const std::string& text, JsonValue& out, size_t max_bytes = 32768);
};

std::string json_escape(const std::string& s);

}  // namespace wlc
