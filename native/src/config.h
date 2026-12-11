// The JSON document that configures a session.
#pragma once

#include <cstdint>
#include <functional>
#include <initializer_list>
#include <memory>
#include <set>
#include <string>

#include <rapidjson/fwd.h>

namespace ml2rec {

// One stream's part. Every reader throws std::invalid_argument, with the path of the key, for a key that
// is missing or has a wrong value.
class ConfigPart {
 public:
  ConfigPart(const rapidjson::Value& object, std::string path);

  bool has(const char* key) const;
  double number(const char* key, double min, double max);
  uint32_t integer(const char* key, uint32_t min, uint32_t max);
  // The index of the key's value.
  size_t choice(const char* key, std::initializer_list<const char*> choices);
  // Throws for a key that nothing read.
  void finish() const;
  [[noreturn]] void fail(const char* key, const std::string& problem) const;

 private:
  const rapidjson::Value& get(const char* key);

  const rapidjson::Value& object_;
  const std::string path_;
  std::set<std::string> read_;
};

// Throws std::invalid_argument.
class ConfigDocument {
 public:
  explicit ConfigDocument(const char* json);
  ~ConfigDocument();

  // Calls `use` with each stream's part and checks that all of the part was read.
  void forEachStream(const std::function<void(const std::string& name, ConfigPart& part)>& use) const;
  bool hasStream(const char* name) const;
  // Top-level session option `main_camera_owner`: "library" (default if omitted) or "app".
  std::string mainCameraOwner() const;

 private:
  std::unique_ptr<rapidjson::Document> document_;
};

}  // namespace ml2rec
