#include "jsonVariant.h"
#include <regex>
#include <stdexcept>
#include <algorithm>
#include <cctype>
#include <charconv>
#include <clocale>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <ostream>

// Platform-specific newline string
#ifdef _WIN32
    const std::string endLineStr = "\r\n";
#else
    const std::string endLineStr = "\n";
#endif

using namespace JsonSerialization;
namespace JsonSerializationInternal 
{
    namespace
    {
        inline bool isIgnorable(char d) {
            return d == ' ' || d == '\n' || d == '\t' || d == '\r';
        }

        inline bool isInteger(double d)
        {
            return d == std::floor(d) && d >= std::numeric_limits<int>::min() && d <= std::numeric_limits<int>::max();
        }

        std::string escapeJson(const std::string& s) {
            std::string out;
            out.reserve(s.size());
            for (char c : s) {
                switch (c) {
                case '"':  out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\n': out += "\\n";  break;
                case '\r': out += "\\r";  break;
                case '\t': out += "\\t";  break;
                case '\b': out += "\\b";  break;
                case '\f': out += "\\f";  break;
                default:
                    if (static_cast<unsigned char>(c) < 0x20)
                    {
                        const char* hexDigits = "0123456789abcdef";
                        out += "\\u00";
                        out += hexDigits[c >> 4];
                        out += hexDigits[c & 0x0F];
                    }
                    else
                        out += c;
                }
            }
            return out;
        }

        // number of code points, UTF-8 continuation bytes are not counted
        size_t utf8Length(const std::string& s)
        {
            return std::count_if(s.begin(), s.end(), [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; });
        }

        inline bool isNumberChar(char c)
        {
            return std::isdigit(static_cast<unsigned char>(c)) || c == '-' || c == '+' || c == '.' || c == 'e' || c == 'E';
        }

        // shortest round-trip representation, independent of the C locale
        std::string numberToJson(double d)
        {
            if (!std::isfinite(d))
                return "null"; // JSON has no NaN/Infinity

            char buffer[32];
#if defined(__cpp_lib_to_chars)
            const auto result = std::to_chars(buffer, buffer + sizeof(buffer), d);
            return std::string(buffer, result.ptr);
#else
            std::snprintf(buffer, sizeof(buffer), "%.15g", d);
            if (std::strtod(buffer, nullptr) != d)
                std::snprintf(buffer, sizeof(buffer), "%.17g", d);

            std::string out(buffer);
            std::replace(out.begin(), out.end(), *std::localeconv()->decimal_point, '.');
            return out;
#endif
        }

        // p points to the first of 4 hex digits
        uint32_t readHex4(const char* p)
        {
            uint32_t value = 0;
            for (int i = 0; i < 4; ++i)
            {
                const char c = p[i];
                if (!std::isxdigit(static_cast<unsigned char>(c)))
                    throw std::runtime_error("Incorrect \\u escaping in string value reading");

                value = value * 16 + static_cast<uint32_t>(c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10);
            }

            return value;
        }

        // pData points to 'u', on return it points to the last consumed hex digit
        uint32_t parseUnicodeEscape(const char*& pData)
        {
            uint32_t codePoint = readHex4(pData + 1);
            pData += 4;
            if (codePoint >= 0xDC00 && codePoint <= 0xDFFF)
                throw std::runtime_error("Unexpected low surrogate in \\u escaping");

            if (codePoint >= 0xD800 && codePoint <= 0xDBFF)
            {
                if (pData[1] != '\\' || pData[2] != 'u')
                    throw std::runtime_error("Missing low surrogate in \\u escaping");

                const uint32_t lowSurrogate = readHex4(pData + 3);
                if (lowSurrogate < 0xDC00 || lowSurrogate > 0xDFFF)
                    throw std::runtime_error("Incorrect low surrogate in \\u escaping");

                codePoint = 0x10000 + ((codePoint - 0xD800) << 10) + (lowSurrogate - 0xDC00);
                pData += 6;
            }

            return codePoint;
        }

        void appendUtf8(std::string& out, uint32_t codePoint)
        {
            if (codePoint < 0x80)
            {
                out.push_back(static_cast<char>(codePoint));
            }
            else if (codePoint < 0x800)
            {
                out.push_back(static_cast<char>(0xC0 | (codePoint >> 6)));
                out.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
            }
            else if (codePoint < 0x10000)
            {
                out.push_back(static_cast<char>(0xE0 | (codePoint >> 12)));
                out.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
            }
            else
            {
                out.push_back(static_cast<char>(0xF0 | (codePoint >> 18)));
                out.push_back(static_cast<char>(0x80 | ((codePoint >> 12) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
            }
        }
    }

    class JsonParser
    {
    public:
        static void fromJson(const std::string& jsonStr, const std::string& jsonSchema, Variant& jsonVariant);
        static void fromJson(const std::string& jsonStr, Variant& jsonVariant);

    private:
        static VariantVector parseArray(const char*& pData);
        static VariantMap parseMap(const char*& pData);
        static Variant parseObject(const char*& pData);
        static std::string parseKey(const char*& pData);
        static Variant parseValue(const char*& pData);
        static std::string parseString(const char*& pData);
        static bool parseBoolean(const char*& pData);
        static double parseNumber(const char*& pData);
        static Variant parseNull(const char*& pData);
        static void gotoValue(const char*& pData);
        static void skipWhitespace(const char*& pData);
        static bool isIgnorable(char d);
    };

    class SchemaValidator
    {
    public:
        static void validate(const Variant& schemaVariant, const Variant& jsonVariant);

    private:
        static const Variant* valueFromMap(const VariantMap& schemaVariantMap, const char* key, Type type, bool required, bool* isRef = nullptr);
        static void compare(const VariantMap& schemaVariantMap, const Variant& jsonVariant, const VariantMap& wholeSchemaVariantMap);
        static void compareMap(const VariantMap& schemaVariantMap, const Variant& jsonVariant, const VariantMap& wholeSchemaVariantMap);
        static void compareVector(const VariantMap& schemaVariantMap, const Variant& jsonVariant, const VariantMap& wholeSchemaVariantMap);
        static void compareString(const VariantMap& schemaVariantMap, const Variant& jsonVariant);
        static void compareNumber(const VariantMap& schemaVariantMap, const Variant& jsonVariant);
        static void compareInteger(const VariantMap& schemaVariantMap, const Variant& jsonVariant);
        static void checkBoolean(const Variant& jsonVariant);
        static void checkNull(const Variant& jsonVariant);
        static void checkEnum(const VariantVector& enumVariantVector, const Variant& jsonVariant);
        static void checkConst(const Variant& constVariant, const Variant& jsonVariant);
        static const VariantMap& fromRef(const std::string& refPath, const VariantMap& wholeSchemaVariantMap);
        static std::vector<std::string> tokenize(const std::string& str, char delim);
    };


///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

    bool JsonParser::isIgnorable(char d)
    {
        return (d == ' ' || d == '\n' || d == '\t' || d == '\r');
    }

    void JsonParser::gotoValue(const char*& pData)
    {
        ++pData;
        skipWhitespace(pData);
        if (*pData == ':')
        {
            pData++;
            skipWhitespace(pData);
            return;
        }

        throw std::runtime_error("Expected value delimiter");
    }

    std::string JsonParser::parseKey(const char*& pData)
    {
        std::string key;
        while (*pData != '\0')
        {
            ++pData;
            char c = *pData;
            if (c == '\"')
                return key;

            key.push_back(c);
        }

        throw std::runtime_error("Missing end of the key");
    }

    std::string JsonParser::parseString(const char*& pData)
    {
        std::string potentionalString;
        while (*pData != '\0')
        {
            ++pData;
            char c = *pData;
            if (c == '\\')  // potentional escaping
            {
                ++pData;
                if (*pData == '\0') {
                    throw std::runtime_error("Incorrect escaping in string value reading at the end");
                }

                c = *pData;
                switch (c) {
                case '"':  potentionalString.push_back('"'); break;
                case '\\': potentionalString.push_back('\\'); break;
                case '/':  potentionalString.push_back('/'); break;
                case 'u':  appendUtf8(potentionalString, parseUnicodeEscape(pData)); break;
                case 'n':  potentionalString.push_back('\n'); break;
                case 'r':  potentionalString.push_back('\r'); break;
                case 't':  potentionalString.push_back('\t'); break;
                case 'b':  potentionalString.push_back('\b'); break;
                case 'f':  potentionalString.push_back('\f'); break;
                default:
                    throw std::runtime_error("Incorrect escaping in string value reading");
                }

                continue;
            }
            if (c == '\"')
            {
                ++pData;
                return potentionalString;
            }

            potentionalString.push_back(c);
        }

        throw std::runtime_error("Not finished string value reading");
    }

    bool JsonParser::parseBoolean(const char*& pData)
    {
        bool t, f;
        t = f = true;
        static const char* trueStr = "true";
        static const char* falseStr = "false";
        for (int i = 0; i < 4; i++)
        {
            char c = *pData;
            if (c == '\0')
                throw std::runtime_error("Unable to parse boolean value");

            ++pData;
            if (trueStr[i] != c)
                t = false;
            if (falseStr[i] != c)
                f = false;
        }

        if (t)
            return true;

        if (f && *pData == 'e')
        {
            pData++;
            return false;
        }

        throw std::runtime_error("Unable to parse boolean value");
    }

    double JsonParser::parseNumber(const char*& pData)
    {
        const char* end = pData;
        while (isNumberChar(*end))
            ++end;

        if (end == pData)
            throw std::runtime_error("Invalid number");

        double result = 0;
#if defined(__cpp_lib_to_chars)
        const auto [ptr, ec] = std::from_chars(pData, end, result);
        if (ec != std::errc() || ptr != end)
            throw std::runtime_error("Invalid number");
#else
        // strtod expects the decimal separator of the current C locale
        std::string token(pData, end);
        std::replace(token.begin(), token.end(), '.', *std::localeconv()->decimal_point);
        char* tokenEnd = nullptr;
        result = std::strtod(token.c_str(), &tokenEnd);
        if (tokenEnd != token.c_str() + token.size())
            throw std::runtime_error("Invalid number");
#endif
        pData = end;
        return result;
    }

    Variant JsonParser::parseNull(const char*& pData)
    {
        static const char* nullStr = "null";
        for (int i = 0; i < 4; i++)
        {
            if (nullStr[i] != *pData)
                throw std::runtime_error("Unable to parse null value");

            pData++;
        }

        return Variant(nullptr);
    }

    Variant JsonParser::parseValue(const char*& pData)
    {
        skipWhitespace(pData);
        Variant variant;
        char c = *pData;
        if (c == '{')
            variant = Variant(parseMap(pData));
        else if (c == '[')
            variant = Variant(parseArray(pData));
        else if (c == '\"')
            variant = Variant(parseString(pData));
        else if (c == 't' || c == 'f')
            variant = Variant(parseBoolean(pData));
        else if (c == 'n')
            variant = Variant(parseNull(pData));
        else if (std::isdigit(static_cast<unsigned char>(c)) || c == '.' || c == '-')
        {
            double d = parseNumber(pData);
            variant = isInteger(d) ? Variant((int)d) : Variant(d);
        }
        else
            throw std::runtime_error("Unknown character when parsing value");

        skipWhitespace(pData);
        c = *pData;
        if (c == ',' || c == '}' || c == ']')
            return variant;

        throw std::runtime_error("Missing delimiter");
    }

    VariantVector JsonParser::parseArray(const char*& pData)
    {
        ++pData;
        VariantVector variantVector;
        while (*pData != '\0')
        {
            skipWhitespace(pData);
            if (*pData == ']')
            {
                ++pData;
                return variantVector;
            }

            variantVector.emplace_back(parseValue(pData));

            skipWhitespace(pData);
            if (*pData == ',')
                ++pData;
        }

        throw std::runtime_error("Unfinished vector");
    }

    VariantMap JsonParser::parseMap(const char*& pData)
    {
        ++pData;
        VariantMap variantMap;
        while (*pData != '\0')
        {
            skipWhitespace(pData);
            if (*pData == '}')
            {
                ++pData;
                return variantMap;
            }

            if (*pData == '\"')
            {
                std::string key = parseKey(pData);
                gotoValue(pData);
                variantMap.insert(std::make_pair(key, parseValue(pData)));
            }
            else
            {
                throw std::runtime_error("Wrong character in json");
            }

            skipWhitespace(pData);
            if (*pData == ',')
                ++pData;
        }

        throw std::runtime_error("Unfinished map");
    }

    Variant JsonParser::parseObject(const char*& pData)
    {
        while (*pData != '\0')
        {
            char c = *pData;
            if (c == '{')
                return Variant(parseMap(pData));
            else if (c == '[')
                return Variant(parseArray(pData));
            else
                throw std::runtime_error("Invalid json - first char");

            ++pData;
        }

        throw std::runtime_error("Missing end of the object");
    }

    void JsonParser::fromJson(const std::string& jsonStr, const std::string& jsonSchema, Variant& jsonVariant)
    {
        Variant schemaVariant;
        fromJson(jsonSchema, schemaVariant);
        fromJson(jsonStr, jsonVariant);
        SchemaValidator().validate(schemaVariant, jsonVariant);
    }

    void JsonParser::skipWhitespace(const char*& pData) {
        while (*pData == ' ' || *pData == '\n' || *pData == '\t' || *pData == '\r')
            ++pData;
    }

    void JsonParser::fromJson(const std::string& jsonStr, Variant& jsonVariant)
    {
        const char* pData = jsonStr.c_str();
        if (jsonStr.size() < 2)
            throw std::runtime_error("No short json");

        skipWhitespace(pData);
        jsonVariant = parseObject(pData);

        skipWhitespace(pData);
        if (*pData != '\0')
            throw std::runtime_error("Unexpected characters after the end of json");
    }
    
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
    void SchemaValidator::validate(const Variant& schemaVariant, const Variant& jsonVariant)
    {
        if (schemaVariant.type() != Type::Map)
            throw std::runtime_error("Bad schema type");

        const auto& schemaVariantMap = schemaVariant.toMap();
        compare(schemaVariantMap, jsonVariant, schemaVariantMap);
    }

    const Variant* SchemaValidator::valueFromMap(const VariantMap& schemaVariantMap, const char* key, Type type, bool required, bool* isRef)
    {
        const auto it = schemaVariantMap.find(key);
        if (it == schemaVariantMap.end())
        {
            if (required)
            {
                const auto refIt = schemaVariantMap.find("$ref");
                if (refIt == schemaVariantMap.end() || isRef == nullptr)
                {
                    throw std::runtime_error(std::string("Missing key in schema: ") + key);
                }
                else
                {
                    if (refIt->second.type() != Type::String)
                        throw std::runtime_error("Expected string for $ref in schema");

                    *isRef = true;
                    return &refIt->second;
                }
            }
            else
            {
                return nullptr;
            }
        }

        if (it->second.type() != type)
            throw std::runtime_error("Expected string for type in schema");

        return &it->second;
    }

    std::vector<std::string> SchemaValidator::tokenize(const std::string& str, char delim)
    {
        std::vector<std::string> outVector;
        size_t start;
        size_t end = 0;

        while ((start = str.find_first_not_of(delim, end)) != std::string::npos)
        {
            end = str.find(delim, start);
            std::string pathStr = str.substr(start, end - start);
            if (pathStr != "#")
                outVector.push_back(pathStr);
        }

        return outVector;
    }

    const VariantMap& SchemaValidator::fromRef(const std::string& refPath, const VariantMap& wholeSchemaVariantMap)
    {
        std::vector<std::string> pathVector = tokenize(refPath, '/');
        const VariantMap* pVariantMap = &wholeSchemaVariantMap;
        for (const std::string& s : pathVector)
        {
            const auto it = pVariantMap->find(s);
            if (it == pVariantMap->end())
                throw std::runtime_error("Unable find ref according path");

            if (it->second.type() != Type::Map)
                throw std::runtime_error("Ref link is not valid");

            pVariantMap = &it->second.toMap();

        }

        return *pVariantMap;
    }

    void SchemaValidator::compare(const VariantMap& schemaVariantMap, const Variant& jsonVariant, const VariantMap& wholeSchemaVariantMap)
    {
        const Variant* pEnum = valueFromMap(schemaVariantMap, "enum", Type::Vector, false);
        if (pEnum)
            checkEnum(pEnum->toVector(), jsonVariant);

        // const may hold a value of any type, so valueFromMap can't be used
        const auto constIt = schemaVariantMap.find("const");
        const bool hasConst = constIt != schemaVariantMap.end();
        if (hasConst)
            checkConst(constIt->second, jsonVariant);

        // enum and const fully constrain the value, so type is optional
        if ((pEnum || hasConst) && !schemaVariantMap.contains("type") && !schemaVariantMap.contains("$ref"))
            return;

        bool isRef = false;
        const std::string& typeStr = valueFromMap(schemaVariantMap, "type", Type::String, true, &isRef)->toString();
        if (isRef)
        {
            compare(fromRef(typeStr, wholeSchemaVariantMap), jsonVariant, wholeSchemaVariantMap);
        }
        else
        {
            if (typeStr == "object")
            {
                compareMap(schemaVariantMap, jsonVariant, wholeSchemaVariantMap);
            }
            else if (typeStr == "array")
            {
                compareVector(schemaVariantMap, jsonVariant, wholeSchemaVariantMap);
            }
            else if (typeStr == "integer")
            {
                compareInteger(schemaVariantMap, jsonVariant);
            }
            else if (typeStr == "number")
            {
                compareNumber(schemaVariantMap, jsonVariant);
            }
            else if (typeStr == "null")
            {
                checkNull(jsonVariant);
            }
            else if (typeStr == "boolean")
            {
                checkBoolean(jsonVariant);
            }
            else if (typeStr == "string")
            {
                compareString(schemaVariantMap, jsonVariant);
            }
            else
            {
                throw std::runtime_error("Unsupported type in json schema");
            }
        }
    }

    void SchemaValidator::compareMap(const VariantMap& schemaVariantMap, const Variant& jsonVariant, const VariantMap& wholeSchemaVariantMap)
    {
        if (jsonVariant.type() != Type::Map)
            throw std::runtime_error("Map required");

        const VariantMap& jsonVariantMap = jsonVariant.toMap();

        // required is independent of properties, it may list keys not described there
        const Variant* pRequiredVariant = valueFromMap(schemaVariantMap, "required", Type::Vector, false);
        if (pRequiredVariant)
        {
            for (const auto& v : pRequiredVariant->toVector())
            {
                if (!jsonVariantMap.contains(v.toString().c_str()))
                    throw std::runtime_error(std::string("Missing key in map: ") + v.toString());
            }
        }

        const Variant* pPropertiesVariant = valueFromMap(schemaVariantMap, "properties", Type::Map, false);
        if (pPropertiesVariant)
        {
            for (const auto& it : pPropertiesVariant->toMap())
            {
                if (it.second.type() != Type::Map)
                    throw std::runtime_error(std::string("Missing map for key: ") + it.first);

                const auto iter = jsonVariantMap.find(it.first);
                if (iter != jsonVariantMap.end())
                    compare(it.second.toMap(), iter->second, wholeSchemaVariantMap);
            }
        }

        const Variant* pMinProperties = valueFromMap(schemaVariantMap, "minProperties", Type::Number, false);
        if (pMinProperties && pMinProperties->toInt() > (int)jsonVariantMap.size())
            throw std::runtime_error("Size of map is smaller as defined in minProperties");

        const Variant* pMaxProperties = valueFromMap(schemaVariantMap, "maxProperties", Type::Number, false);
        if (pMaxProperties && pMaxProperties->toInt() < (int)jsonVariantMap.size())
            throw std::runtime_error("Size of map is greater as defined in maxProperties");

        const Variant* pDependentRequired = valueFromMap(schemaVariantMap, "dependentRequired", Type::Map, false);
        if (pDependentRequired)
            throw std::runtime_error("not supported dependentRequired");
    }

    void SchemaValidator::compareVector(const VariantMap& schemaVariantMap, const Variant& jsonVariant, const VariantMap& wholeSchemaVariantMap)
    {
        // without items any content of the vector is allowed
        const auto it = schemaVariantMap.find("items");
        const VariantMap* pSchemaVariantMap = nullptr;
        const VariantVector* pSchemaVariantVector = nullptr;
        if (it != schemaVariantMap.end())
        {
            if (it->second.type() == Type::Map)
            {
                pSchemaVariantMap = &it->second.toMap();
            }
            else if (it->second.type() == Type::Vector)
            {
                const auto& schemaVariantVector = it->second.toVector();
                if (schemaVariantVector.empty())
                    throw std::runtime_error("Expected non empty schema vector");

                if (schemaVariantVector.size() == 1)
                {
                    const auto& schVariant = schemaVariantVector[0];
                    if (schVariant.type() != Type::Map)
                        throw std::runtime_error("Expected map for items vector in schema");

                    pSchemaVariantMap = &schVariant.toMap();
                }
                else
                {
                    pSchemaVariantVector = &schemaVariantVector;
                }
            }
            else
            {
                throw std::runtime_error("Expected map or vector for items in schema");
            }
        }

        if (jsonVariant.type() != Type::Vector)
            throw std::runtime_error("Expected vector for items");

        const auto& variantVector = jsonVariant.toVector();
        if (pSchemaVariantMap != nullptr)
        {
            for (const auto& v : variantVector)
                compare(*pSchemaVariantMap, v, wholeSchemaVariantMap);
        }
        else if (pSchemaVariantVector != nullptr)
        {
            if (variantVector.size() != pSchemaVariantVector->size())
                throw std::runtime_error("Different size for heterogenous schema vector and checked vector");

            for (size_t i = 0; i < variantVector.size(); i++)
            {
                const auto& schVariant = pSchemaVariantVector->at(i);
                if (schVariant.type() != Type::Map)
                    throw std::runtime_error("Expected map in json schema vector");

                compare(schVariant.toMap(), variantVector[i], wholeSchemaVariantMap);
            }
        }

        const Variant* pMinItems = valueFromMap(schemaVariantMap, "minItems", Type::Number, false);
        if (pMinItems && pMinItems->toInt() > (int)variantVector.size())
            throw std::runtime_error("Too short vector");

        const Variant* pMaxItems = valueFromMap(schemaVariantMap, "maxItems", Type::Number, false);
        if (pMaxItems && pMaxItems->toInt() < (int)variantVector.size())
            throw std::runtime_error("Too long vector");

        const Variant* pMinContains = valueFromMap(schemaVariantMap, "minContains", Type::Number, false);
        if (pMinContains && pMinContains->toInt() > (int)variantVector.size())
            throw std::runtime_error("Too short vector");

        const Variant* pMaxContains = valueFromMap(schemaVariantMap, "maxContains", Type::Number, false);
        if (pMaxContains && pMaxContains->toInt() < (int)variantVector.size())
            throw std::runtime_error("Too long vector");

        const Variant* pUniqueItems = valueFromMap(schemaVariantMap, "uniqueItems", Type::Bool, false);
        if (pUniqueItems && pUniqueItems->toBool() && variantVector.size() > 1)
        {
            for (size_t i = 0; i < variantVector.size(); i++)
            {
                for (size_t j = i + 1; j < variantVector.size(); j++)
                {
                    if (variantVector[i] == variantVector[j])
                        throw std::runtime_error("Some items in vector are not unique");
                }
            }
        }
    }

    void SchemaValidator::compareString(const VariantMap& schemaVariantMap, const Variant& jsonVariant)
    {
        if (jsonVariant.type() != Type::String)
            throw std::runtime_error("Expected string value");

        const std::string& value = jsonVariant.toString();
        const int length = (int)utf8Length(value);
        const Variant* pMinLength = valueFromMap(schemaVariantMap, "minLength", Type::Number, false);
        if (pMinLength && pMinLength->toInt() > length)
            throw std::runtime_error(std::string("Too short string: ") + value);

        const Variant* pMaxLength = valueFromMap(schemaVariantMap, "maxLength", Type::Number, false);
        if (pMaxLength && pMaxLength->toInt() < length)
            throw std::runtime_error(std::string("Too long string: ") + value);

        const Variant* pPattern = valueFromMap(schemaVariantMap, "pattern", Type::String, false);
        if (pPattern)
        {
            std::regex expr(pPattern->toString());
            std::smatch sm;
            if (!std::regex_match(value, sm, expr))
                throw std::runtime_error(std::string("String doesn't match the pattern: ") + pPattern->toString());
        }

        const Variant* pFormat = valueFromMap(schemaVariantMap, "format", Type::String, false);
        if (pFormat)
        {
            // todo test and finish this
            std::string exprStr;
            const std::string& format = pFormat->toString();
            if (format == "date-time")
                exprStr = ""; //todo
            else if (format == "date")
                exprStr = ""; //todo
            else if (format == "time")
                exprStr = ""; //todo
            else if (format == "email")
                exprStr = R"((?:[a-z0-9!#$%&'*+/=?^_`{|}~-]+(?:\.[a-z0-9!#$%&'*+/=?^_`{|}~-]+)*|"(?:[\x01-\x08\x0b\x0c\x0e-\x1f\x21\x23-\x5b\x5d-\x7f]|\\[\x01-\x09\x0b\x0c\x0e-\x7f])*")@(?:(?:[a-z0-9](?:[a-z0-9-]*[a-z0-9])?\.)+[a-z0-9](?:[a-z0-9-]*[a-z0-9])?|\[(?:(?:(2(5[0-5]|[0-4][0-9])|1[0-9][0-9]|[1-9]?[0-9]))\.){3}(?:(2(5[0-5]|[0-4][0-9])|1[0-9][0-9]|[1-9]?[0-9])|[a-z0-9-]*[a-z0-9]:(?:[\x01-\x08\x0b\x0c\x0e-\x1f\x21-\x5a\x53-\x7f]|\\[\x01-\x09\x0b\x0c\x0e-\x7f])+)\])";
            else if (format == "hostname")
                exprStr = R"(^(([a-zA-Z0-9]|[a-zA-Z0-9][a-zA-Z0-9\-]*[a-zA-Z0-9])\.)*([A-Za-z0-9]|[A-Za-z0-9][A-Za-z0-9\-]*[A-Za-z0-9])$");
            else if (format == "ipv4")
                exprStr = R"(^(([0-9]|[1-9][0-9]|1[0-9]{2}|2[0-4][0-9]|25[0-5])\.){3}([0-9]|[1-9][0-9]|1[0-9]{2}|2[0-4][0-9]|25[0-5])$)";
            else if (format == "ipv6")
                exprStr = R"((([0-9a-fA-F]{1,4}:){7,7}[0-9a-fA-F]{1,4}|([0-9a-fA-F]{1,4}:){1,7}:|([0-9a-fA-F]{1,4}:){1,6}:[0-9a-fA-F]{1,4}|([0-9a-fA-F]{1,4}:){1,5}(:[0-9a-fA-F]{1,4}){1,2}|([0-9a-fA-F]{1,4}:){1,4}(:[0-9a-fA-F]{1,4}){1,3}|([0-9a-fA-F]{1,4}:){1,3}(:[0-9a-fA-F]{1,4}){1,4}|([0-9a-fA-F]{1,4}:){1,2}(:[0-9a-fA-F]{1,4}){1,5}|[0-9a-fA-F]{1,4}:((:[0-9a-fA-F]{1,4}){1,6})|:((:[0-9a-fA-F]{1,4}){1,7}|:)|fe80:(:[0-9a-fA-F]{0,4}){0,4}%[0-9a-zA-Z]{1,}|::(ffff(:0{1,4}){0,1}:){0,1}((25[0-5]|(2[0-4]|1{0,1}[0-9]){0,1}[0-9])\.){3,3}(25[0-5]|(2[0-4]|1{0,1}[0-9]){0,1}[0-9])|([0-9a-fA-F]{1,4}:){1,4}:((25[0-5]|(2[0-4]|1{0,1}[0-9]){0,1}[0-9])\.){3,3}(25[0-5]|(2[0-4]|1{0,1}[0-9]){0,1}[0-9])))";
            else if (format == "uri")
                exprStr = ""; //todo
            else if (format == "json-pointer") // todo consider this
                exprStr = "";

            if (!exprStr.empty())
            {
                std::regex expr(exprStr);
                std::smatch sm;
                if (!std::regex_match(value, sm, expr))
                    throw std::runtime_error(std::string("String doesn't match the format pattern: ") + format);
            }
        }
    }

    void SchemaValidator::compareNumber(const VariantMap& schemaVariantMap, const Variant& jsonVariant)
    {
        if (jsonVariant.type() != Type::Number)
            throw std::runtime_error("Expected numeric value");

        double value = jsonVariant.toNumber();
        const Variant* pMinimum = valueFromMap(schemaVariantMap, "minimum", Type::Number, false);
        if (pMinimum && pMinimum->toNumber() > value)
            throw std::runtime_error("Numeric value is smaller than minimum");

        const Variant* pMaximum = valueFromMap(schemaVariantMap, "maximum", Type::Number, false);
        if (pMaximum && pMaximum->toNumber() < value)
            throw std::runtime_error("Numeric value is greater than maximum");

        const Variant* pExclusiveMinimum = valueFromMap(schemaVariantMap, "exclusiveMinimum", Type::Number, false);
        if (pExclusiveMinimum && pExclusiveMinimum->toNumber() >= value)
            throw std::runtime_error("Numeric value is smaller than exclusive minimum");

        const Variant* pExclusiveMaximum = valueFromMap(schemaVariantMap, "exclusiveMaximum", Type::Number, false);
        if (pExclusiveMaximum && pExclusiveMaximum->toNumber() <= value)
            throw std::runtime_error("Numeric value is greater than exclusive maximum");

        const Variant* pMultipleOf = valueFromMap(schemaVariantMap, "multipleOf", Type::Number, false);
        if (pMultipleOf)
        {
            const double multipleOf = pMultipleOf->toNumber();
            if (multipleOf <= 0)
                throw std::runtime_error("Multiple of has to be a positive number");

            // relative tolerance, e.g. 0.3 / 0.1 gives 2.9999999999999996
            const double quotient = value / multipleOf;
            if (std::fabs(quotient - std::round(quotient)) > 1e-12 * std::max(1.0, std::fabs(quotient)))
                throw std::runtime_error("Multiple of division must be an integer");
        }
    }

    void SchemaValidator::compareInteger(const VariantMap& schemaVariantMap, const Variant& jsonVariant)
    {
        if (jsonVariant.type() != Type::Number)
            throw std::runtime_error("Expected numeric value");

        // json schema integer is any number without fraction, not limited to the int range
        const double value = jsonVariant.toNumber();
        if (value != std::floor(value))
            throw std::runtime_error("Expected integer value");

        compareNumber(schemaVariantMap, jsonVariant);
    }

    void SchemaValidator::checkBoolean(const Variant& jsonVariant)
    {
        if (jsonVariant.type() != Type::Bool)
            throw std::runtime_error("Expected boolean value");
    }

    void SchemaValidator::checkNull(const Variant& jsonVariant)
    {
        if (jsonVariant.type() != Type::Null)
            throw std::runtime_error("Expected null value");
    }

    void SchemaValidator::checkEnum(const VariantVector& enumVariantVector, const Variant& jsonVariant)
    {
        if (std::find(enumVariantVector.begin(), enumVariantVector.end(), jsonVariant) == enumVariantVector.end())
            throw std::runtime_error("Value is not one of the enum values");
    }

    void SchemaValidator::checkConst(const Variant& constVariant, const Variant& jsonVariant)
    {
        if (!(constVariant == jsonVariant))
            throw std::runtime_error("Value is not equal to the const value");
    }
}

//////////////////////////////////////////////////////////////////////////////////////////////////////
//////////////////////////////////////////////////////////////////////////////////////////////////////

bool Variant::fromJson(const std::string& jsonStr, Variant& jsonVariant, std::string* errorStr /*= nullptr*/)
{
    try
    {
        JsonSerializationInternal::JsonParser::fromJson(jsonStr, jsonVariant);
    }
    catch (const std::exception& e)
    {
        if (errorStr)
            *errorStr = e.what();

        return false;
    }

    return true;
}

bool Variant::fromJson(const std::string& jsonStr, const std::string& jsonSchema, Variant& jsonVariant, std::string* errorStr /*= nullptr*/)
{
    try
    {
        JsonSerializationInternal::JsonParser::fromJson(jsonStr, jsonSchema, jsonVariant);
    }
    catch (const std::exception& e)
    {
        if (errorStr)
            *errorStr = e.what();

        return false;
    }

    return true;
}

Variant::Variant()
{
    type_ = Type::Empty;
    pData_.pData = nullptr;
}

Variant::Variant(std::nullptr_t)
{
    type_ = Type::Null;
    pData_.pData = nullptr;
}

Variant::Variant(int value)
    : Variant((double)value)
{
}

Variant::Variant(double value)
{
    type_ = Type::Number;
    pData_.numberValue = value;
}

Variant::Variant(bool value)
{
    type_ = Type::Bool;
    pData_.boolValue = value;
}

Variant::Variant(const char* value)
: Variant(std::move(std::string(value)))
{
}

Variant::Variant(const std::string& value)
{
    type_ = Type::String;
    pData_.pData = new std::string(value);
}

Variant::Variant(std::string&& value) noexcept
{
    type_ = Type::String;
    pData_.pData = new std::string(std::move(value));
}

Variant::Variant(const VariantVector& value)
{
    type_ = Type::Vector;
    pData_.pData = new VariantVector(value);
}

Variant::Variant(VariantVector&& value) noexcept
{
    type_ = Type::Vector;
    pData_.pData = new VariantVector(std::move(value));
}

Variant::Variant(const VariantMap& value)
{
    type_ = Type::Map;
    pData_.pData = new VariantMap(value);
}

Variant::Variant(VariantMap&& value) noexcept
{
    type_ = Type::Map;
    pData_.pData = new VariantMap(std::move(value));
}

Variant::Variant(const Variant& value)
{
    copyAll(value);
}

Variant::Variant(Variant&& value) noexcept
{
    moveAll(std::move(value));
}

Variant& Variant::operator=(const Variant& value)
{
    if (this != &value)
    {
        clear();
        copyAll(value);
    }
    return *this;
}

bool Variant::operator==(const Variant& r) const
{
    if (type_ != r.type_)
        return false;

    switch (type_)
    {
    case Type::Empty:
    case Type::Null:
        return true;

    case Type::Number:
        return pData_.numberValue == r.pData_.numberValue;

    case Type::Bool:
        return pData_.boolValue == r.pData_.boolValue;

    case Type::String:
        return *((const std::string*)pData_.pData) == *((const std::string*)r.pData_.pData);

    case Type::Vector:
        return *((const VariantVector*)pData_.pData) == *((const VariantVector*)r.pData_.pData);

    case Type::Map:
        return *((const VariantMap*)pData_.pData) == *((const VariantMap*)r.pData_.pData);

    default:
        return false;
    }
}

Variant& Variant::operator=(Variant&& value)noexcept
{
    if (this != &value)
    {
        clear();
        moveAll(std::move(value));
    }

    return *this;
}

Variant::~Variant()
{
    clear();
}

Type Variant::type() const
{
    return type_;
}

bool Variant::isEmpty() const
{
    return (type_ == Type::Empty);
}

bool Variant::isNull() const
{
    return (type_ == Type::Null);
}

int Variant::toInt() const
{
    if (type_ == Type::Number)
        return (int)pData_.numberValue;

    throw std::runtime_error("Not integer in variant");
}

double Variant::toNumber() const
{
    if (type_ == Type::Number)
        return pData_.numberValue;

    throw std::runtime_error("Not number in variant");
}

bool Variant::toBool() const
{
    if (type_ == Type::Bool)
        return pData_.boolValue;

    throw std::runtime_error("Not bool in variant");
}

const std::string& Variant::toString() const
{
    if (type_ == Type::String)
        return *(std::string*)pData_.pData;

    throw std::runtime_error("Not string in variant");
}

const VariantVector& Variant::toVector() const
{
    if (type_ == Type::Vector)
        return *(VariantVector*)pData_.pData;

    throw std::runtime_error("Not vector in variant");
}

const VariantMap& Variant::toMap() const
{
    if (type_ == Type::Map)
        return *(VariantMap*)pData_.pData;

    throw std::runtime_error("Not map in variant");
}

std::string Variant::toJson(bool pretty/* = false*/) const
{
    int intend = 0;
    if (pretty)
        return _toJson(intend);

    return _toJson();
}

void Variant::clear()
{
    switch (type_)
    {
    case Type::Number:
    case Type::Bool:
        break;

    case Type::String:
    {
        std::string* pString = (std::string*)pData_.pData;
        delete pString;
    }
    break;

    case Type::Vector:
        delete (VariantVector*)pData_.pData;
        break;

    case Type::Map:
        delete (VariantMap*)pData_.pData;
        break;

    default:
        break;
    }

    pData_.pData = nullptr;
    type_ = Type::Empty;
}

void Variant::copyAll(const Variant& value)
{
    type_ = value.type_;
    pData_.pData = nullptr;
    switch (type_)
    {
    case Type::Null:
        pData_.pData = nullptr;
        break;

    case Type::Number:
        pData_.numberValue = value.pData_.numberValue;
        break;

    case Type::Bool:
        pData_.boolValue = value.pData_.boolValue;
        break;

    case Type::String:
        pData_.pData = new std::string(*(std::string*)value.pData_.pData);
        break;

    case Type::Vector:
        pData_.pData = new VariantVector(*((VariantVector*)value.pData_.pData));
        break;

    case Type::Map:
        pData_.pData = new VariantMap(*((VariantMap*)value.pData_.pData));
        break;

    default:
        break;
    }
}

void Variant::moveAll(Variant&& value) noexcept
{
    pData_ = value.pData_;
    type_ = value.type_;
    value.pData_.pData = nullptr;
    value.type_ = Type::Empty;
}

std::string Variant::_toJson() const
{
    switch (type_)
    {
    case Type::Null:
        return "null";

    case Type::Number:
        return JsonSerializationInternal::numberToJson(pData_.numberValue);

    case Type::Bool:
        return pData_.boolValue ? "true" : "false";

    case Type::String:
        return std::string("\"") + JsonSerializationInternal::escapeJson(*((std::string*)pData_.pData)) + "\"";

    case Type::Vector:
    {
        VariantVector* pJsonVariantVector = (VariantVector*)pData_.pData;
        if (pJsonVariantVector->empty())
        {
            return "[]";
        }
        else
        {
            std::string resultStr("[");
            for (Variant& jsonVariant : *pJsonVariantVector)
                resultStr += jsonVariant._toJson() + ",";

            resultStr[resultStr.size() - 1] = ']';
            return resultStr;
        }
    }
    break;

    case Type::Map:
    {
        VariantMap* pJsonVariantMap = (VariantMap*)pData_.pData;
        if (pJsonVariantMap->empty())
        {
            return "{}";
        }
        else
        {
            std::string resultStr("{");
            for (auto& it : *pJsonVariantMap)
                resultStr += "\"" + JsonSerializationInternal::escapeJson(it.first) + "\":" + it.second._toJson() + ",";

            resultStr[resultStr.size() - 1] = '}';
            return resultStr;
        }
    }
    break;

    default:
        return "";
    }

    return "";
}

std::string Variant::_toJson(int& intend) const
{
    switch (type_)
    {
    case Type::Null:
        return "null";

    case Type::Number:
        return JsonSerializationInternal::numberToJson(pData_.numberValue);

    case Type::Bool:
        return pData_.boolValue ? "true" : "false";

    case Type::String:
        return std::string("\"") + JsonSerializationInternal::escapeJson(*((std::string*)pData_.pData)) + "\"";

    case Type::Vector:
    {
        VariantVector* pJsonVariantVector = (VariantVector*)pData_.pData;
        if (pJsonVariantVector->empty())
        {
            return "[]";
        }
        else
        {
            intend += 4;
            std::string resultStr("[" + endLineStr);
            for (Variant& jsonVariant : *pJsonVariantVector)
            {
                if (intend > 0)
                    resultStr += std::string(intend, ' ');

                resultStr += jsonVariant._toJson(intend) + "," + endLineStr;
            }

            intend -= 4;
            resultStr.erase(resultStr.size() - endLineStr.size() - 1); // trailing ",<endLine>"
            resultStr += endLineStr + std::string(intend, ' ') + "]";
            return resultStr;
        }
    }
    break;

    case Type::Map:
    {
        VariantMap* pJsonVariantMap = (VariantMap*)pData_.pData;
        if (pJsonVariantMap->empty())
        {
            return "{}";
        }
        else
        {
            std::string resultStr("{");
            intend += 4;
            for (auto& it : *pJsonVariantMap)
            {
                resultStr += endLineStr;
                if (intend > 0)
                    resultStr += std::string(intend, ' ');

                resultStr += "\"" + JsonSerializationInternal::escapeJson(it.first) + "\": " + it.second._toJson(intend) + ",";
            }

            intend -= 4;
            resultStr.pop_back();
            resultStr += endLineStr + std::string(intend, ' ') + "}";
            return resultStr;
        }
    }
    break;

    default:
        return "";
    }

    return "";
}

void Variant::_value(int& val) const
{
    if (type_ == Type::Number)
        val = (int)pData_.numberValue;
    else
        throw std::runtime_error("Not integer in variant");

}
void Variant::_value(double& val) const
{
    if (type_ == Type::Number)
        val = pData_.numberValue;
    else
        throw std::runtime_error("Not number in variant");
}

void Variant::_value(bool& val) const
{
    if (type_ == Type::Bool)
        val = pData_.boolValue;
    else
        throw std::runtime_error("Not bool in variant");
}

void Variant::_value(std::string& val) const
{
    if (type_ == Type::String)
        val = *((std::string*)pData_.pData);
    else
        throw std::runtime_error("Not string in variant");
}
