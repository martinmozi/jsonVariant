#include <catch2/catch_all.hpp>
#include "../include/jsonVariant.h"

namespace {
    std::string constSchema{ R"(
    {
        "type": "object",
        "properties": {
            "version": {
                "type": "integer",
                "const": 2
            },
            "kind": {
                "const": "team"
            },
            "nothing": {
                "const": null
            },
            "point": {
                "const": {"x": 1, "y": [2, 3]}
            }
        }
    })" };

    bool validate(const std::string& json, std::string& errorStr)
    {
        JsonSerialization::Variant variant;
        return JsonSerialization::Variant::fromJson(json, constSchema, variant, &errorStr);
    }
}

TEST_CASE("Const accepts equal value", "[const]") {
    std::string errorStr;
    REQUIRE(validate(R"({"version": 2, "kind": "team", "nothing": null})", errorStr));
    REQUIRE(validate(R"({"version": 2.0})", errorStr));
    REQUIRE(validate(R"({"point": {"y": [2, 3], "x": 1}})", errorStr));
    REQUIRE(errorStr.empty());
}

TEST_CASE("Const rejects different value", "[const]") {
    std::string errorStr;
    REQUIRE_FALSE(validate(R"({"version": 3})", errorStr));
    REQUIRE(errorStr == "Value is not equal to the const value");
    REQUIRE_FALSE(validate(R"({"kind": "Team"})", errorStr));
    REQUIRE_FALSE(validate(R"({"nothing": false})", errorStr));
    REQUIRE_FALSE(validate(R"({"point": {"x": 1, "y": [3, 2]}})", errorStr));
}
