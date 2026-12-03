#include <catch2/catch_all.hpp>
#include "../include/jsonVariant.h"

namespace {
    bool validate(const std::string& json, const std::string& schema, std::string& errorStr)
    {
        JsonSerialization::Variant variant;
        return JsonSerialization::Variant::fromJson(json, schema, variant, &errorStr);
    }
}

TEST_CASE("String length counts code points", "[minLength][maxLength]") {
    const std::string schema{ R"({
        "type": "object",
        "properties": { "name": { "type": "string", "minLength": 3, "maxLength": 3 } }
    })" };

    std::string errorStr;
    REQUIRE(validate(R"({"name": "čaj"})", schema, errorStr));
    REQUIRE(validate(R"({"name": "\u010daj"})", schema, errorStr));
    REQUIRE(validate(R"({"name": "a😀b"})", schema, errorStr));
    REQUIRE_FALSE(validate(R"({"name": "čajk"})", schema, errorStr));
    REQUIRE_FALSE(validate(R"({"name": "ča"})", schema, errorStr));
}

TEST_CASE("Object without properties", "[properties][required]") {
    std::string errorStr;
    REQUIRE(validate(R"({"a": 1, "b": "x"})", R"({"type": "object"})", errorStr));
    REQUIRE_FALSE(validate(R"([1])", R"({"type": "object"})", errorStr));

    const std::string schema{ R"({"type": "object", "required": ["id"]})" };
    REQUIRE(validate(R"({"id": 5})", schema, errorStr));
    REQUIRE_FALSE(validate(R"({"name": "x"})", schema, errorStr));
    REQUIRE(errorStr == "Missing key in map: id");
}

TEST_CASE("Required key not listed in properties", "[required]") {
    const std::string schema{ R"({
        "type": "object",
        "required": ["id", "name"],
        "properties": { "name": { "type": "string" } }
    })" };

    std::string errorStr;
    REQUIRE(validate(R"({"id": 1, "name": "x"})", schema, errorStr));
    REQUIRE_FALSE(validate(R"({"name": "x"})", schema, errorStr));
}

TEST_CASE("Array without items", "[items]") {
    const std::string schema{ R"({
        "type": "object",
        "properties": { "list": { "type": "array", "maxItems": 3 } }
    })" };

    std::string errorStr;
    REQUIRE(validate(R"({"list": [1, "two", null]})", schema, errorStr));
    REQUIRE_FALSE(validate(R"({"list": [1, 2, 3, 4]})", schema, errorStr));
    REQUIRE_FALSE(validate(R"({"list": "no array"})", schema, errorStr));
}

TEST_CASE("multipleOf accepts decimal divisors", "[multipleOf]") {
    const std::string schema{ R"({
        "type": "object",
        "properties": {
            "price": { "type": "number", "multipleOf": 0.01 },
            "step": { "type": "number", "multipleOf": 0.1 },
            "even": { "type": "integer", "multipleOf": 2 }
        }
    })" };

    std::string errorStr;
    REQUIRE(validate(R"({"price": 19.99, "step": 0.3, "even": 10})", schema, errorStr));
    REQUIRE(validate(R"({"price": 1000000.07})", schema, errorStr));
    REQUIRE_FALSE(validate(R"({"price": 19.995})", schema, errorStr));
    REQUIRE_FALSE(validate(R"({"step": 0.35})", schema, errorStr));
    REQUIRE_FALSE(validate(R"({"even": 7})", schema, errorStr));

    REQUIRE_FALSE(validate(R"({"step": 1})", R"({"type": "object", "properties": {"step": {"type": "number", "multipleOf": 0}}})", errorStr));
    REQUIRE(errorStr == "Multiple of has to be a positive number");
}

TEST_CASE("Integer outside of int range", "[integer]") {
    const std::string schema{ R"({
        "type": "object",
        "properties": { "id": { "type": "integer", "multipleOf": 2 } }
    })" };

    std::string errorStr;
    REQUIRE(validate(R"({"id": 4000000000})", schema, errorStr));
    REQUIRE(validate(R"({"id": -9007199254740992})", schema, errorStr));
    REQUIRE(validate(R"({"id": 1e20})", schema, errorStr));
    REQUIRE(validate(R"({"id": 2.0})", schema, errorStr));
    REQUIRE_FALSE(validate(R"({"id": 4000000000.5})", schema, errorStr));
    REQUIRE(errorStr == "Expected integer value");
}
