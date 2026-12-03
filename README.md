jsonVariant is a generic C++ library for deserializing JSON strings to the recursive variants and serializing recursive variants to JSON strings

# Installation

The library consists of the header `include/jsonVariant.h` and the source `src/jsonVariant.cpp`. Either add both files to your project, or build and install the library with cmake (static by default, use `-DBUILD_SHARED_LIBS=ON` for a shared one) and link it:

```cmake
find_package(jsonVariant REQUIRED)
target_link_libraries(yourTarget PRIVATE jsonVariant::jsonVariant)
```

# Prerequisities

No addtional dependencies except C++ standard libraries. C++20 compiler is required.

# Build & Install

* `cmake -DCMAKE_BUILD_TYPE=Release -DBUILD_EXAMPLES=ON .` - Replace _Release_ with _Debug_ for a build with debug symbols.
* `cmake . && make install` - use sudo user for installing to system directories on Linux

# Usage

Read json string to recursive variant structure. For advanced json schema validation and parsing with generic approach see [examples](https://github.com/martinmozi/jsonVariant/tree/master/examples/deserialization.cpp)

```c++
#include "jsonVariant.h"

namespace
{
    struct Team
    {
        struct Player
        {
            std::string name;
            double averageScoring;
        };
        
        int64_t id;
        std::string coach;
        std::string assistant;
        std::vector<Player> players;
    };
    
    std::string jsonString(R"(
    {
        "id": 2,
        "coach": "Samuel Motivator",
        "assistant": null,
        "players": [{
                "name": "Stephen",
                "averageScoring": 16.4
            },
            {
                "name": "Anthony",
                "averageScoring": 14.8
            }
        ]
    })");
}

int main()
{
    std::string errorStr;
    JsonSerialization::Variant variant;
    if (!JsonSerialization::Variant::fromJson(jsonString, variant, &errorStr))
    {
        printf("Unable to parse json with error: %s", errorStr.c_str());
        return -1;
    }
    
    Team team;
    const JsonSerialization::VariantMap & objectMap = variant.toMap();
    team.id = objectMap.at("id").toInt64();
    team.coach = objectMap.at("coach").toString();
    if (!objectMap.at("assistant").isNull())
        team.coach = objectMap.at("assistant").toString();
    
    const JsonSerialization::VariantVector & playersVector = objectMap.at("players").toVector();
    for (const JsonSerialization::Variant & v : playersVector)
    {
        Team::Player player;
        const JsonSerialization::VariantMap & playersMap = v.toMap();
        player.name = playersMap.at("name").toString();
        player.averageScoring = playersMap.at("averageScoring").toDouble();
        team.players.push_back(player);
    }
    
    return 0;
}
```

Create recursive structure and than flush it as json string

```c++

#include "jsonVariant.h"

namespace
{
    struct Team
    {
        struct Player
        {
            std::string name;
            double averageScoring;
        };
        
        int64_t id;
        std::string coach;
        std::string assistant;
        std::vector<Player> players;
    };
}

int main()
{
    Team team;
    team.id = 2;
    team.coach = "Samuel Motivator";
    team.players =
    {
        { "Stephen", 16.4 },
        { "Anthony", 14.8 }
    };
    
    JsonSerialization::VariantVector playersVector;
    for (const Team::Player & player : team.players)
    {
        playersVector.push_back(std::move(JsonSerialization::VariantMap
        {
            { "name", player.name },
            { "averageScoring", player.averageScoring }
        }));
    }
    
    JsonSerialization::VariantMap variantMap
    {
        { "id", team.id },
        { "coach", team.coach },
        { "assistant", nullptr },
        { "players", std::move(playersVector) }
    };
    
    JsonSerialization::Variant finalVariant(variantMap);
    printf("%s", finalVariant.toJson().c_str());
    return 1;
}

```

# Known issues
- **Escaping in keys:** map keys are parsed without escape handling, e.g. `"a\"b"` as a key is not parsed correctly.
