#include "JsonParser.h"

#include <stack>
#include <string>
#include <cctype>
#include <algorithm>
#include <limits>
#include <format>

#include "OutputOperations.h"

#ifndef __LINUX__
#pragma warning(disable: 4715)
#pragma warning(disable: 26800)
#endif

constexpr char openCurlyBracket = '{';
constexpr char closeCurlyBracket = '}';
constexpr char openSquareBracket = '[';
constexpr char closeSquareBracket = ']';
constexpr char comma = ',';
constexpr char colon = ':';

static bool isNumber(std::string_view source);

static bool isStringSymbol(char symbol);

std::pair<std::string, json::JsonObject> pop(std::stack<std::pair<std::string, json::JsonObject>>& processingData);

namespace json
{
	using ConstJSONIterator = JsonObject::Iterator;

	utility::JsonVariantType<JsonObject> JsonParser::parseValue(const std::string& value)
	{
		if (isStringSymbol(*value.begin()) && isStringSymbol(*value.rbegin()))
		{
			return std::string(value.begin() + 1, value.end() - 1);
		}
		else if (value == "true" || value == "false")
		{
			return value == "true";
		}
		else if (value == "null")
		{
			return nullptr;
		}
		else if (isNumber(value))
		{
			if (value.find('.') != std::string::npos)
			{
				return std::stod(value);
			}
			else
			{
				if (value.find('-') != std::string::npos)
				{
					return std::stoll(value);
				}
				else if (uint64_t valueToInsert = std::stoull(value); valueToInsert > static_cast<uint64_t>((std::numeric_limits<int64_t>::max)()))
				{
					return valueToInsert;
				}
				else
				{
					return std::stoll(value);
				}
			}
		}

		throw std::runtime_error("Can't parse value");

		return nullptr;
	}

	void JsonParser::insertValue(std::string_view key, const std::string& value, JsonObject& object)
	{
		object[key] = JsonParser::parseValue(value);
	}

	char JsonParser::interpretEscapeSymbol(char symbol)
	{
		switch (symbol)
		{
		case 'n':
			return '\n';

		case 't':
			return '\t';

		case '"':
			return '"';

		case '\\':
			return '\\';

		case 'r':
			return '\r';

		case 'b':
			return '\b';

		case 'f':
			return '\f';

		default:
			throw std::runtime_error(std::format("Wrong escape symbol: {}", symbol));
		}

		return symbol;
	}

	void JsonParser::interpretUnicodeSymbol(std::string_view input, size_t& index, std::string& out)
	{
		auto readHex4 = [](std::string_view input, size_t& index)
			{
				if (index + 4 > input.size())
				{
					throw std::runtime_error("Incomplete Unicode escape");
				}

				uint16_t value = 0;

				for (int i = 0; i < 4; i++)
				{
					char c = input[index++];

					value <<= 4;

					if (c >= '0' && c <= '9')
					{
						value |= c - '0';
					}
					else if (c >= 'a' && c <= 'f')
					{
						value |= c - 'a' + 10;
					}
					else if (c >= 'A' && c <= 'F')
					{
						value |= c - 'A' + 10;
					}
					else
					{
						throw std::runtime_error("Invalid Unicode hex digit");
					}
				}

				return value;
			};

		uint32_t cp = readHex4(input, index);

		if (cp >= 0xD800 && cp <= 0xDBFF) // High surrogate
		{
			if (index + 6 > input.size() || input[index] != '\\' || input[index + 1] != 'u')
			{
				throw std::runtime_error("Missing low surrogate");
			}

			index += 2;

			uint32_t low = readHex4(input, index);

			if (low < 0xDC00 || low > 0xDFFF)
			{
				throw std::runtime_error("Invalid low surrogate");
			}

			cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
		}
		else if (cp >= 0xDC00 && cp <= 0xDFFF) // Unpaired low surrogate
		{
			throw std::runtime_error("Unexpected low surrogate");
		}

		if (cp <= 0x7F)
		{
			out += static_cast<char>(cp);
		}
		else if (cp <= 0x7FF)
		{
			out += static_cast<char>(0xC0 | (cp >> 6));
			out += static_cast<char>(0x80 | (cp & 0x3F));
		}
		else if (cp <= 0xFFFF)
		{
			out += static_cast<char>(0xE0 | (cp >> 12));
			out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
			out += static_cast<char>(0x80 | (cp & 0x3F));
		}
		else if (cp <= 0x10FFFF)
		{
			out += static_cast<char>(0xF0 | (cp >> 18));
			out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
			out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
			out += static_cast<char>(0x80 | (cp & 0x3F));
		}
		else
		{
			throw std::runtime_error("Invalid Unicode code point");
		}
	}

	void JsonParser::parse()
	{
		enum class CommentType
		{
			singleLine,
			multiline,
			none
		};

		std::stack<std::pair<std::string, JsonObject>> processingData;
		std::string key;
		std::string value;
		bool startString = false;
		CommentType commentType = CommentType::none;
		bool escapeSymbol = false;

		for (size_t index = 0; index < rawData.size(); index++)
		{
			char c = rawData[index];

			if (!escapeSymbol && c == '\\')
			{
				escapeSymbol = true;

				continue;
			}
			else if (escapeSymbol)
			{
				escapeSymbol = false;

				if (c == 'u')
				{
					index++;

					JsonParser::interpretUnicodeSymbol(rawData, index, value);

					index--;
				}
				else
				{
					value += JsonParser::interpretEscapeSymbol(c);
				}

				continue;
			}

			if (commentType == CommentType::none)
			{
				if (!startString && isStringSymbol(c))
				{
					startString = true;
				}
				else if (startString && isStringSymbol(c))
				{
					startString = false;
				}
			}

			if (startString)
			{
				value += c;

				continue;
			}

			switch (commentType)
			{
			case CommentType::singleLine:
				if (c == '\n')
				{
					commentType = CommentType::none;
				}

				continue;

			case CommentType::multiline:
				if (c == '*' && rawData.at(index + 1) == '/')
				{
					commentType = CommentType::none;

					index++;
				}

				continue;

			case CommentType::none:
				if (c == '/')
				{
					switch (rawData.at(index + 1))
					{
					case '/':
						commentType = CommentType::singleLine;

						break;

					case '*':
						commentType = CommentType::multiline;
						break;

					default:
						throw std::runtime_error("Wrong CommentType");
					}

					continue;
				}

				break;
			default:
				break;
			}

			if (std::isspace(static_cast<uint8_t>(c)))
			{
				continue;
			}

			switch (c)
			{
			case openCurlyBracket:
				processingData.emplace(std::move(key), JsonObject::createDefaultJsonObject<utility::JsonVariantTypeEnum::jJSONObject>());

				break;

			case closeCurlyBracket:
			{
				auto [topKey, top] = pop(processingData);

				if (value.size())
				{
					top[std::move(key)] = JsonParser::parseValue(value);

					value.clear();
				}

				if (processingData.size())
				{
					if (topKey.size())
					{
						processingData.top().second[std::move(topKey)] = std::move(top);
					}
					else
					{
						processingData.top().second.emplace_back(std::move(top));
					}
				}
				else
				{
					parsedData = std::move(top);
				}
			}

			break;

			case openSquareBracket:
				processingData.emplace(std::move(key), JsonObject::createDefaultJsonObject<utility::JsonVariantTypeEnum::jJSONArray>());

				break;

			case closeSquareBracket:
			{
				auto [topKey, top] = pop(processingData);

				if (value.size())
				{
					top.emplace_back(JsonObject(JsonParser::parseValue(value)));

					value.clear();
				}

				if (processingData.size())
				{
					if (topKey.size())
					{
						processingData.top().second[std::move(topKey)] = std::move(top);
					}
					else
					{
						processingData.top().second.emplace_back(std::move(top));
					}
				}
				else
				{
					parsedData = std::move(top);
				}
			}

			break;

			case comma:
				if (isNumber(value) || (value.size() && isStringSymbol(*value.begin()) && isStringSymbol(*value.rbegin())) || (value == "true" || value == "false" || value == "null"))
				{
					if (processingData.top().second.is<json::JsonObject>())
					{
						processingData.top().second[std::move(key)] = JsonParser::parseValue(value);
					}
					else if (processingData.top().second.is<std::vector<json::JsonObject>>())
					{
						processingData.top().second.emplace_back(JsonObject(JsonParser::parseValue(value)));
					}
					else
					{
						throw std::runtime_error(std::format("Can't add value to {}", processingData.top().second.getType().name()));
					}

					value.clear();
				}
				else if (value.size())
				{
					value += c;
				}

				break;

			case colon:
				if (value.size() > 2)
				{
					key = std::string(value.begin() + 1, value.end() - 1);

					value.clear();
				}
				else
				{
					throw std::runtime_error(std::format("Wrong key: {}", key));
				}

				break;

			default:
				value += c;
			}
		}
	}

	JsonObject* JsonParser::find(std::string_view key, bool recursive)
	{
		std::queue<JsonObject*> objects;

		objects.push(&parsedData);

		while (objects.size())
		{
			JsonObject* current = objects.front();
			bool isObject = current->is<JsonObject>();

			objects.pop();

			for (auto it = current->begin(); it != current->end(); ++it)
			{
				JsonObject& value = *it;

				if (isObject)
				{
					if (it.key() == key)
					{
						return &value;
					}
				}

				if (recursive && value.is<JsonObject>() || value.is<std::vector<JsonObject>>())
				{
					objects.push(&value);
				}
			}
		}

		return nullptr;
	}

	const JsonObject* JsonParser::find(std::string_view key, bool recursive) const
	{
		std::queue<const JsonObject*> objects;

		objects.push(&parsedData);

		while (objects.size())
		{
			const JsonObject* current = objects.front();
			bool isObject = current->is<JsonObject>();

			objects.pop();

			for (auto it = current->begin(); it != current->end(); ++it)
			{
				const JsonObject& value = *it;

				if (isObject)
				{
					if (it.key() == key)
					{
						return &value;
					}
				}

				if (recursive && value.is<JsonObject>() || value.is<std::vector<JsonObject>>())
				{
					objects.push(&value);
				}
			}
		}

		return nullptr;
	}

	JsonParser::JsonParser(std::string_view data) :
		rawData(utility::toUTF8JSON(data, CP_UTF8))
	{
		this->parse();
	}

	JsonParser::JsonParser(std::istream& inputStream)
	{
		if (!inputStream.good())
		{
			throw exceptions::WrongInputStreamException(inputStream);
		}

		rawData = utility::toUTF8JSON((std::ostringstream() << inputStream.rdbuf()).str(), CP_UTF8);

		this->parse();
	}

	JsonParser::JsonParser(std::istream&& inputStream) :
		JsonParser(inputStream)
	{

	}

	JsonParser::JsonParser(const JsonObject& data) :
		parsedData(data)
	{

	}

	JsonParser::JsonParser(const JsonParser& other) :
		rawData(other.rawData),
		parsedData(other.parsedData)
	{

	}

	JsonParser::JsonParser(JsonParser&& other) noexcept :
		rawData(std::move(other.rawData)),
		parsedData(std::move(other.parsedData))
	{

	}

	JsonParser& JsonParser::operator = (const JsonParser& other)
	{
		rawData = other.rawData;
		parsedData = other.parsedData;

		return *this;
	}

	JsonParser& JsonParser::operator = (JsonParser&& other) noexcept
	{
		rawData = std::move(other.rawData);
		parsedData = std::move(other.parsedData);

		return *this;
	}

#if defined(__LINUX__) || defined(__ANDROID__)
	void JsonParser::setJSONData(std::string_view jsonData, std::string_view codePage)
	{
		rawData = utility::toUTF8JSON(jsonData, codePage);

		this->parse();
	}
#else
	void JsonParser::setJSONData(std::string_view jsonData, uint32_t codePage)
	{
		rawData = utility::toUTF8JSON(jsonData, codePage);

		this->parse();
	}
#endif

	void JsonParser::setJSONData(std::string_view jsonData)
	{
		rawData = jsonData;

		this->parse();
	}

	void JsonParser::setJSONData(std::istream& inputStream)
	{
		if (!inputStream.good())
		{
			throw exceptions::WrongInputStreamException(inputStream);
		}

		rawData = utility::toUTF8JSON((std::ostringstream() << inputStream.rdbuf()).str(), CP_UTF8);

		this->parse();
	}

	void JsonParser::setJSONData(std::istream&& inputStream)
	{
		if (!inputStream.good())
		{
			throw exceptions::WrongInputStreamException(inputStream);
		}

		rawData = utility::toUTF8JSON((std::ostringstream() << inputStream.rdbuf()).str(), CP_UTF8);

		this->parse();
	}

	void JsonParser::setJSONData(std::string&& jsonData)
	{
		rawData = std::move(jsonData);

		this->parse();
	}

	JsonObject::ConstIterator JsonParser::begin() const noexcept
	{
		return parsedData.begin();
	}

	JsonObject::ConstIterator JsonParser::end() const noexcept
	{
		return parsedData.end();
	}

	const std::string& JsonParser::getRawData() const
	{
		return rawData;
	}

	const std::string& JsonParser::operator * () const
	{
		return rawData;
	}

	const JsonObject& JsonParser::getParsedData() const
	{
		return parsedData;
	}

	void JsonParser::getParsedData(JsonObject& object) noexcept
	{
		object = std::move(parsedData);
	}

	JsonParser::operator std::string() const
	{
		JsonObject::ConstIterator begin = this->begin();
		JsonObject::ConstIterator end = this->end();
		std::string offset = "  ";
		std::string result = "{\n";

		while (begin != end)
		{
			JsonObject::ConstIterator check = begin;
			const JsonObject& value = *check;

			if (std::optional<std::string_view> key = check.key())
			{
				result += std::format(R"({}"{}": )", offset, *key);
			}
			else
			{
				result += offset;
			}

			result += utility::outputJsonType(value, ++check == end, offset);

			++begin;
		}

		return result.append("}");
	}

	std::istream& operator >> (std::istream& inputStream, JsonParser& parser)
	{
		parser.setJSONData(inputStream);

		return inputStream;
	}

	std::ostream& operator << (std::ostream& outputStream, const JsonParser& parser)
	{
		JsonObject::ConstIterator begin = parser.begin();
		JsonObject::ConstIterator end = parser.end();
		std::string offset;

		if (parser.parsedData.is<json::JsonObject>())
		{
			offset = "  ";

			outputStream << '{' << std::endl;
		}
		else if (parser.parsedData.is<std::vector<json::JsonObject>>())
		{
			offset = "  ";

			outputStream << '[' << std::endl;
		}

		while (begin != end)
		{
			JsonObject::ConstIterator check = begin;
			const JsonObject& value = *check;

			if (std::optional<std::string_view> key = check.key())
			{
				outputStream << std::format(R"({}"{}": )", offset, *key);
			}
			else
			{
				outputStream << offset;
			}

			utility::outputJsonType(outputStream, value, ++check == end, offset);

			++begin;
		}

		if (parser.parsedData.is<json::JsonObject>())
		{
			outputStream << '}';
		}
		else if (parser.parsedData.is<std::vector<json::JsonObject>>())
		{
			outputStream << ']';
		}

		return outputStream;
	}
}

bool isNumber(std::string_view source)
{
	if (source.empty())
	{
		return false;
	}

	if (std::all_of(source.begin(), source.end(), [](char c) { constexpr std::string_view symbols = "0123456789-."; return std::find(symbols.begin(), symbols.end(), c) != symbols.end(); }))
	{
		size_t check = 0;

		for (char c : source)
		{
			if (c == '.')
			{
				check++;
			}
		}

		if (check > 1)
		{
			return false;
		}

		return true;
	}

	return false;
}

bool isStringSymbol(char symbol)
{
	return symbol == '"';
}

std::pair<std::string, json::JsonObject> pop(std::stack<std::pair<std::string, json::JsonObject>>& processingData)
{
	std::pair<std::string, json::JsonObject> result = std::move(processingData.top());

	processingData.pop();

	return result;
}
