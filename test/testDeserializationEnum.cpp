#include <catch2/catch_all.hpp>
#include "../include/jsonVariant.h"

namespace {
    std::string enumSchema{ R"(
    {
        "type": "object",
        "properties": {
            "color": {
                "type": "string",
                "enum": ["red", "green", "blue"]
            },
            "anything": {
                "enum": ["auto", 42, null, true, [1, 2], {"a": 1}]
            }
        }
    })" };

    bool validate(const std::string& json, std::string& errorStr)
    {
        JsonSerialization::Variant variant;
        return JsonSerialization::Variant::fromJson(json, enumSchema, variant, &errorStr);
    }
}

TEST_CASE("Enum accepts listed values", "[enum]") {
    std::string errorStr;
    REQUIRE(validate(R"({"color": "green", "anything": "auto"})", errorStr));
    REQUIRE(validate(R"({"anything": 42})", errorStr));
    REQUIRE(validate(R"({"anything": 42.0})", errorStr));
    REQUIRE(validate(R"({"anything": null})", errorStr));
    REQUIRE(validate(R"({"anything": true})", errorStr));
    REQUIRE(validate(R"({"anything": [1, 2]})", errorStr));
    REQUIRE(validate(R"({"anything": {"a": 1}})", errorStr));
    REQUIRE(errorStr.empty());
}

TEST_CASE("Enum rejects unlisted values", "[enum]") {
    std::string errorStr;
    REQUIRE_FALSE(validate(R"({"color": "yellow"})", errorStr));
    REQUIRE(errorStr == "Value is not one of the enum values");
    REQUIRE_FALSE(validate(R"({"anything": "42"})", errorStr));
    REQUIRE_FALSE(validate(R"({"anything": false})", errorStr));
    REQUIRE_FALSE(validate(R"({"anything": [2, 1]})", errorStr));
}
