#include "naming.h"

#include <cctype>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace sen_godot
{

namespace
{

[[nodiscard]] bool isUpper(char c) { return std::isupper(static_cast<unsigned char>(c)) != 0; }
[[nodiscard]] bool isLower(char c) { return std::islower(static_cast<unsigned char>(c)) != 0; }
[[nodiscard]] bool isDigit(char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; }
[[nodiscard]] bool isAlnum(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0; }

[[nodiscard]] std::vector<std::string_view> split(std::string_view text, char delim)
{
  std::vector<std::string_view> parts;
  std::size_t start = 0;
  while (start <= text.size())
  {
    const auto end = text.find(delim, start);
    const auto stop = end == std::string_view::npos ? text.size() : end;
    if (stop > start)
    {
      parts.push_back(text.substr(start, stop - start));
    }
    start = stop + 1;
  }
  return parts;
}

/// GDScript identifiers cannot start with a digit.
[[nodiscard]] std::string guardLeadingDigit(std::string name)
{
  if (name.empty() || isDigit(name.front()))
  {
    name.insert(0, "T");
  }
  return name;
}

/// Names a generated member or argument cannot take: GDScript keywords and built-in names, and the
/// members every Object and RefCounted has. Using one would not parse, or would shadow or
/// override the engine's member.
[[nodiscard]] bool isReserved(std::string_view name)
{
  static const std::unordered_set<std::string_view> reserved {
    // Keywords and literals.
    "and", "as", "assert", "await", "break", "breakpoint", "class", "class_name", "const", "continue", "elif",
    "else", "enum", "extends", "false", "for", "func", "if", "in", "is", "match", "namespace", "not", "null",
    "or", "pass", "preload", "return", "self", "signal", "static", "super", "trait", "true", "var", "void",
    "when", "while", "yield", "PI", "TAU", "INF", "NAN",
    // Built-in types usable as identifiers only at the cost of shadowing them.
    "bool", "int", "float",
    // Global functions a member would shadow.
    "abs", "clamp", "is_instance_valid", "len", "load", "max", "min", "print", "range", "str", "type_exists",
    // Object and RefCounted members.
    "add_user_signal", "call", "call_deferred", "callv", "can_translate_messages", "cancel_free", "connect",
    "disconnect", "emit_signal", "free", "get", "get_class", "get_incoming_connections", "get_indexed",
    "get_instance_id", "get_meta", "get_meta_list", "get_method_list", "get_property_list", "get_reference_count",
    "get_script", "get_signal_connection_list", "get_signal_list", "has_meta", "has_method", "has_signal",
    "has_user_signal", "init_ref", "is_blocking_signals", "is_class", "is_connected", "is_queued_for_deletion",
    "notification", "notify_property_list_changed", "property_can_revert", "property_get_revert", "reference",
    "remove_meta", "remove_user_signal", "script", "set", "set_block_signals", "set_deferred", "set_indexed",
    "set_message_translation", "set_meta", "set_script", "to_string", "tr", "tr_n", "unreference",
    "script_changed", "property_list_changed"};
  return reserved.count(name) != 0;
}

[[nodiscard]] std::string guardReserved(std::string name)
{
  if (isReserved(name))
  {
    name.push_back('_');
  }
  return name;
}

}  // namespace

std::string gdClassName(std::string_view qualifiedName)
{
  std::string result;
  bool capitalizeNext = true;
  for (const char c: qualifiedName)
  {
    if (!isAlnum(c))
    {
      // `.`, `_`, `-` and anything else not valid in an identifier start a new word.
      capitalizeNext = true;
      continue;
    }
    result.push_back(capitalizeNext ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : c);
    capitalizeNext = false;
  }
  return guardLeadingDigit(std::move(result));
}

std::string snakeCase(std::string_view name)
{
  std::string result;
  for (std::size_t i = 0; i < name.size(); ++i)
  {
    const char c = name[i];
    if (!isAlnum(c))
    {
      if (!result.empty() && result.back() != '_')
      {
        result.push_back('_');
      }
      continue;
    }

    if (isUpper(c) && !result.empty() && result.back() != '_')
    {
      const char prev = name[i - 1];
      const bool nextIsLower = i + 1 < name.size() && isLower(name[i + 1]);
      // fooBar -> foo_bar; HTTPServer -> http_server (the S starts a word); MetersU32 -> meters_u32.
      if (isLower(prev) || (isUpper(prev) && nextIsLower))
      {
        result.push_back('_');
      }
    }
    result.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
  }

  while (!result.empty() && result.back() == '_')
  {
    result.pop_back();
  }
  return guardLeadingDigit(std::move(result));
}

std::string gdIdentifier(std::string_view name) { return guardReserved(snakeCase(name)); }

std::string gdConstantName(std::string_view name)
{
  auto result = snakeCase(name);
  for (auto& c: result)
  {
    c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  }
  return guardReserved(std::move(result));
}

std::filesystem::path gdScriptPath(std::string_view qualifiedName)
{
  const auto segments = split(qualifiedName, '.');
  std::filesystem::path path;
  for (std::size_t i = 0; i + 1 < segments.size(); ++i)
  {
    path /= snakeCase(segments[i]);
  }
  path /= snakeCase(segments.empty() ? qualifiedName : segments.back()) + ".gd";
  return path;
}

}  // namespace sen_godot
