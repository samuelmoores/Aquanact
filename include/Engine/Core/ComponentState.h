#pragma once

#include "Engine/Core/Component.h"
#include "Engine/Core/ProjectStateFormat.h"

#include <algorithm>
#include <charconv>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>

// A record carries the factory ID followed by opaque payload fields.
namespace ComponentState
{
	using Record = std::vector<std::string>;
	inline constexpr auto Marker = "properties";

	inline Record Capture(const Component& component)
	{
		const auto properties = component.Properties();
		if (properties.empty() && component.preservedProperties.empty())
			return {};
		Record record{ component.Name(), Marker, std::to_string(component.PropertySchemaVersion()) };
		for (const auto& property : properties)
		{
			if (!property.write)
				continue;
			std::ostringstream value;
			value.imbue(std::locale::classic());
			value << std::setprecision(std::numeric_limits<float>::max_digits10);
			std::visit([&](const auto& field)
			{
				using T = std::decay_t<decltype(field)>;
				if constexpr (std::is_same_v<T, glm::vec2>)
					value << field.x << ' ' << field.y;
				else if constexpr (std::is_same_v<T, glm::vec3>)
					value << field.x << ' ' << field.y << ' ' << field.z;
				else
					value << field;
			}, property.read(component));
			const auto encoded = value.str();
			record.push_back(property.key);
			record.push_back(ProjectStateFormat::HexEncode(encoded.data(), encoded.size()));
		}
		for (const auto& [key, value] : component.preservedProperties)
		{
			record.push_back(key);
			record.push_back(value);
		}
		return record;
	}

	// Implement on components that can upgrade older property records.
	class Migration
	{
	public:
		virtual ~Migration() = default;
		virtual bool MigrateProperties(int fromVersion, Record& record) const = 0;
	};

	inline bool Restore(Component& component, Record record)
	{
		if (record.size() < 3 || record[1] != Marker || record.front() != component.Name())
			return false;
		const auto& versionText = record[2];
		int version = 0;
		const auto parsed = std::from_chars(versionText.data(), versionText.data() + versionText.size(), version);
		const int latest = component.PropertySchemaVersion();
		if (parsed.ec != std::errc{} || parsed.ptr != versionText.data() + versionText.size()
			|| version < 1 || version > latest)
			return false;
		if (version < latest)
		{
			const auto* migration = dynamic_cast<const Migration*>(&component);
			if (!migration || !migration->MigrateProperties(version, record))
				return false;
		}
		if (record.size() < 3 || (record.size() - 3) % 2 != 0)
			return false;
		const auto properties = component.Properties();
		auto candidate = std::vector<std::pair<const ComponentProperty*, ComponentProperty::Value>>{};
		auto unknown = component.preservedProperties;
		for (std::size_t i = 3; i < record.size(); i += 2)
		{
			const auto it = std::find_if(properties.begin(), properties.end(), [&](const auto& property)
			{
				return property.key == record[i] && property.write;
			});
			if (it == properties.end())
			{
				unknown.emplace_back(record[i], record[i + 1]);
				continue;
			}
			auto value = it->read(component);
			const auto decoded = ProjectStateFormat::HexDecode(record[i + 1]);
			if (!record[i + 1].empty() && decoded.empty())
				return false;
			std::istringstream stream(decoded);
			stream.imbue(std::locale::classic());
			const bool valid = std::visit([&](auto& field)
			{
				using T = std::decay_t<decltype(field)>;
				if constexpr (std::is_same_v<T, std::string>)
				{
					field = decoded;
					return true;
				}
				else if constexpr (std::is_same_v<T, glm::vec2> || std::is_same_v<T, glm::vec3>)
				{
					for (glm::length_t i = 0; i < field.length(); ++i)
						if (!(stream >> field[i]) || !std::isfinite(field[i]))
							return false;
					return stream.peek() == std::char_traits<char>::eof();
				}
				else
					return static_cast<bool>(stream >> field) && stream.peek() == std::char_traits<char>::eof();
			}, value);
			if (!valid)
				return false;
			candidate.emplace_back(&*it, std::move(value));
		}
		std::vector<std::pair<const ComponentProperty*, ComponentProperty::Value>> previous;
		for (const auto& [property, value] : candidate)
		{
			previous.emplace_back(property, property->read(component));
			if (!property->write(component, value))
			{
				for (auto it = previous.rbegin(); it != previous.rend(); ++it)
					it->first->write(component, it->second);
				return false;
			}
		}
		component.preservedProperties = std::move(unknown);
		return true;
	}

	inline void Append(std::string& output, const Record& record)
	{
		for (const auto& field : record)
			output += ";" + ProjectStateFormat::EscapeField(field);
	}
}
