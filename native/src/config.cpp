#include "config.h"

#include <rapidjson/document.h>
#include <rapidjson/error/en.h>

#include <sstream>
#include <stdexcept>

namespace ml2rec {

ConfigPart::ConfigPart(const rapidjson::Value& object, std::string path)
    : object_(object), path_(std::move(path)) {
  if (!object_.IsObject()) {
    throw std::invalid_argument(path_ + ": not an object");
  }
  std::set<std::string> keys;
  for (const auto& member : object_.GetObject()) {
    if (!keys.insert(member.name.GetString()).second) {
      fail(member.name.GetString(), "given twice");
    }
  }
}

void ConfigPart::fail(const char* key, const std::string& problem) const {
  throw std::invalid_argument(path_ + "." + key + ": " + problem);
}

bool ConfigPart::has(const char* key) const { return object_.HasMember(key); }

const rapidjson::Value& ConfigPart::get(const char* key) {
  const auto member = object_.FindMember(key);
  if (member == object_.MemberEnd()) {
    fail(key, "missing");
  }
  read_.insert(key);
  return member->value;
}

double ConfigPart::number(const char* key, double min, double max) {
  const rapidjson::Value& value = get(key);
  if (!value.IsNumber() || !(value.GetDouble() >= min && value.GetDouble() <= max)) {
    std::ostringstream problem;
    problem << "must be a number from " << min << " to " << max;
    fail(key, problem.str());
  }
  return value.GetDouble();
}

uint32_t ConfigPart::integer(const char* key, uint32_t min, uint32_t max) {
  const rapidjson::Value& value = get(key);
  if (!value.IsUint() || value.GetUint() < min || value.GetUint() > max) {
    fail(key, "must be an integer from " + std::to_string(min) + " to " + std::to_string(max));
  }
  return value.GetUint();
}

size_t ConfigPart::choice(const char* key, std::initializer_list<const char*> choices) {
  const rapidjson::Value& value = get(key);
  std::string problem = "must be one of";
  size_t index = 0;
  for (const char* choice : choices) {
    if (value.IsString() && std::string(value.GetString()) == choice) {
      return index;
    }
    problem += std::string(" ") + choice;
    ++index;
  }
  fail(key, problem);
}

void ConfigPart::finish() const {
  for (const auto& member : object_.GetObject()) {
    if (read_.count(member.name.GetString()) == 0) {
      fail(member.name.GetString(), "unknown");
    }
  }
}

ConfigDocument::ConfigDocument(const char* json) : document_(std::make_unique<rapidjson::Document>()) {
  // Iterative: a document nested too deep must not end the app.
  document_->Parse<rapidjson::kParseIterativeFlag>(json);
  if (document_->HasParseError()) {
    throw std::invalid_argument(std::string("not JSON: ") +
                                rapidjson::GetParseError_En(document_->GetParseError()) + " at byte " +
                                std::to_string(document_->GetErrorOffset()));
  }
  if (!document_->IsObject()) {
    throw std::invalid_argument("not an object");
  }
  const auto version = document_->FindMember("version");
  if (version == document_->MemberEnd() || !version->value.IsInt() || version->value.GetInt() != 1) {
    throw std::invalid_argument("version: must be 1");
  }
  const auto streams = document_->FindMember("streams");
  if (streams == document_->MemberEnd()) {
    throw std::invalid_argument("streams: missing");
  }
  ConfigPart(streams->value, "streams");  // checks it
}

ConfigDocument::~ConfigDocument() = default;

void ConfigDocument::forEachStream(
    const std::function<void(const std::string& name, ConfigPart& part)>& use) const {
  for (const auto& member : (*document_)["streams"].GetObject()) {
    ConfigPart part(member.value, std::string("streams.") + member.name.GetString());
    use(member.name.GetString(), part);
    part.finish();
  }
}

bool ConfigDocument::hasStream(const char* name) const {
  return (*document_)["streams"].HasMember(name);
}

std::string ConfigDocument::mainCameraOwner() const {
  const auto member = document_->FindMember("main_camera_owner");
  if (member == document_->MemberEnd()) {
    return "library";
  }
  if (member->value.IsString()) {
    const std::string owner(member->value.GetString());
    if (owner == "library" || owner == "app") {
      return owner;
    }
  }
  throw std::invalid_argument("main_camera_owner: must be one of library, app");
}

}  // namespace ml2rec
