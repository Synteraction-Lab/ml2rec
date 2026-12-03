// The streams are what the registry says they are.
#include <gtest/gtest.h>

#include <rapidjson/document.h>
#include <rapidjson/stringbuffer.h>
#include <rapidjson/writer.h>

#include <algorithm>
#include <fstream>
#include <sstream>
#include <stdexcept>

#include "ml2rec/ml2rec.h"
#include "stream_factory.h"

namespace {

using namespace ml2rec;
using rapidjson::Document;
using rapidjson::Value;

class Registry : public ::testing::Test {
 protected:
  Registry() {
    std::ifstream in(ML2REC_REGISTRY);
    std::stringstream text;
    text << in.rdbuf();
    document_.Parse(text.str().c_str());
  }
  const Value& streams() { return document_["streams"]; }
  // A stream's part with every option at its default, but one that is replaced.
  std::unique_ptr<StreamBase> make(const std::string& name, const std::string& option = "",
                                   double value = 0) {
    Value part(rapidjson::kObjectType);
    const Value& entry = streams()[name.c_str()];
    if (entry.HasMember("options")) {
      for (const auto& o : entry["options"].GetObject()) {
        Value v;
        if (option == o.name.GetString()) {
          if (std::string(o.value["type"].GetString()) == "integer") v.SetInt64(std::llround(value));
          else v.SetDouble(value);
        } else {
          v.CopyFrom(o.value["default"], document_.GetAllocator());
        }
        part.AddMember(Value(o.name, document_.GetAllocator()), v, document_.GetAllocator());
      }
    }
    const auto& classes = streamFactories();
    const auto c = std::find_if(classes.begin(), classes.end(),
                                [&](const StreamFactory& other) { return name == other.name; });
    if (c == classes.end()) return nullptr;
    ConfigPart config(part, name);
    auto stream = c->make(config);
    config.finish();
    return stream;
  }

  Document document_;
};

TEST_F(Registry, HasEveryStream) {
  ASSERT_FALSE(document_.HasParseError());
  EXPECT_EQ(streams().MemberCount(), streamFactories().size());
  for (const StreamFactory& c : streamFactories()) {
    EXPECT_TRUE(streams().HasMember(c.name)) << c.name;
  }
}

TEST_F(Registry, SaysWhatTheStreamsAre) {
  for (const auto& entry : streams().GetObject()) {
    const std::string name = entry.name.GetString();
    const auto stream = make(name);  // throws if the options are not the stream's
    ASSERT_NE(stream, nullptr) << name;
    EXPECT_EQ(stream->label(), name);
    EXPECT_EQ(static_cast<int>(stream->getRecordableTypeId()), entry.value["vrs_class"].GetInt()) << name;
    EXPECT_EQ(stream->getStreamFlavor(), entry.value["flavor"].GetString()) << name;
    EXPECT_EQ(stream->getTags().at("source_clock"), entry.value["source_clock"].GetString()) << name;
  }
}

TEST_F(Registry, HasTheLimitsOfTheOptions) {
  int checked = 0;
  for (const auto& entry : streams().GetObject()) {
    if (!entry.value.HasMember("options")) continue;
    for (const auto& o : entry.value["options"].GetObject()) {
      if (!o.value.HasMember("min")) continue;
      const std::string name = entry.name.GetString(), option = o.name.GetString();
      const double min = o.value["min"].GetDouble(), max = o.value["max"].GetDouble();
      const double step = std::string(o.value["type"].GetString()) == "integer" ? 1 : 0.01;
      EXPECT_NO_THROW(make(name, option, min)) << name << " " << option;
      EXPECT_NO_THROW(make(name, option, max)) << name << " " << option;
      EXPECT_THROW(make(name, option, min - step), std::invalid_argument) << name << " " << option;
      EXPECT_THROW(make(name, option, max + step), std::invalid_argument) << name << " " << option;
      ++checked;
    }
  }
  EXPECT_GE(checked, 11);
}

// The core refuses, in the resolvers' words, an option that cannot be recorded beside another stream:
// a config that skips the resolvers must not record a black or stolen camera.
TEST_F(Registry, CoreRefusesWhatTheResolversRefuse) {
  int checked = 0;
  for (const auto& entry : streams().GetObject()) {
    if (!entry.value.HasMember("option_needs")) continue;
    for (const auto& needs : entry.value["option_needs"].GetObject()) {
      if (!needs.value.HasMember("not_with")) continue;
      const Value& option = entry.value["options"][needs.name.GetString()];
      for (const auto& other : needs.value["not_with"].GetObject()) {
        Document config(rapidjson::kObjectType);
        auto& a = config.GetAllocator();
        Value streamsPart(rapidjson::kObjectType);
        for (const char* name : {entry.name.GetString(), other.name.GetString()}) {
          Value part(rapidjson::kObjectType);
          for (const auto& o : streams()[name]["options"].GetObject()) {
            Value v;
            v.CopyFrom(o.value["default"], a);
            part.AddMember(Value(o.name, a), v, a);
          }
          streamsPart.AddMember(Value(name, a), part, a);
        }
        Value& changed = streamsPart[entry.name.GetString()][needs.name.GetString()];
        changed.CopyFrom(option["default"] == option["max"] ? option["min"] : option["max"], a);
        config.AddMember("version", 1, a);
        config.AddMember("streams", streamsPart, a);
        rapidjson::StringBuffer json;
        rapidjson::Writer<rapidjson::StringBuffer> writer(json);
        config.Accept(writer);

        ml2rec_session* s = nullptr;
        ASSERT_EQ(ml2rec_session_create(&s), ML2REC_OK);
        EXPECT_EQ(ml2rec_session_configure(s, json.GetString()), ML2REC_ERR_INVALID_ARG) << json.GetString();
        EXPECT_EQ(std::string(ml2rec_last_error()),
                  std::string("session_configure: streams.") + entry.name.GetString() + "." +
                      needs.name.GetString() + ": not while " + other.name.GetString() +
                      " is recorded: " + other.value.GetString());
        ml2rec_session_destroy(s);
        ++checked;
      }
    }
  }
  EXPECT_GE(checked, 1);
}

}  // namespace
