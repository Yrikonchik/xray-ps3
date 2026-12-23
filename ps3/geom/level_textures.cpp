#include "level_textures.h"

#include <cmath>
#include <cstddef>
#include <cstdlib>

namespace ps3geom
{
namespace
{
std::string trim(const std::string& text)
{
    std::size_t first = 0;
    while (first < text.size() && (text[first] == ' ' || text[first] == '\t' || text[first] == '\r'))
        ++first;
    std::size_t last = text.size();
    while (last > first && (text[last - 1] == ' ' || text[last - 1] == '\t' || text[last - 1] == '\r'))
        --last;
    return text.substr(first, last - first);
}

std::string lower_ascii(std::string text)
{
    for (char& c : text)
        if (c >= 'A' && c <= 'Z')
            c = (char)(c - 'A' + 'a');
    return text;
}

bool contains_ci(const std::string& text, const char* needle)
{
    const std::string haystack = lower_ascii(text);
    const std::string find = lower_ascii(needle);
    return haystack.find(find) != std::string::npos;
}
} // namespace

std::string normalize_texture_name(const std::string& name)
{
    std::string result = lower_ascii(trim(name));
    for (char& c : result)
        if (c == '/')
            c = '\\';
    if (result.size() > 4 && result.compare(result.size() - 4, 4, ".dds") == 0)
        result.resize(result.size() - 4);
    return result;
}

bool parse_detail_associations(const char* data, std::size_t size,
    std::map<std::string, DetailAssociation>& out, std::string* error)
{
    out.clear();
    if (data == nullptr || size == 0)
    {
        if (error != nullptr)
            *error = "empty textures.ltx";
        return false;
    }

    const char* cursor = data;
    const char* const end = data + size;
    /* UTF-8 BOM on some SDK/game files. */
    if (size >= 3 && (unsigned char)cursor[0] == 0xEF && (unsigned char)cursor[1] == 0xBB &&
        (unsigned char)cursor[2] == 0xBF)
        cursor += 3;

    bool in_association = false;
    bool saw_section = false;

    while (cursor < end)
    {
        const char* newline = cursor;
        while (newline < end && *newline != '\n')
            ++newline;
        std::string line(cursor, std::size_t(newline - cursor));
        cursor = newline < end ? newline + 1 : end;
        line = trim(line);
        if (line.empty() || line[0] == ';' || line[0] == '#')
            continue;

        if (line[0] == '[')
        {
            const std::size_t close = line.find(']');
            if (close == std::string::npos)
                continue;
            const std::string section = lower_ascii(trim(line.substr(1, close - 1)));
            in_association = section == "association";
            if (in_association)
                saw_section = true;
            continue;
        }
        if (!in_association)
            continue;

        const std::size_t equals = line.find('=');
        if (equals == std::string::npos)
            continue;
        const std::string key = normalize_texture_name(line.substr(0, equals));
        if (key.empty())
            continue;

        const std::string value = line.substr(equals + 1);
        std::vector<std::string> fields;
        std::size_t start = 0;
        for (;;)
        {
            const std::size_t comma = value.find(',', start);
            fields.push_back(trim(value.substr(start, comma == std::string::npos ? std::string::npos : comma - start)));
            if (comma == std::string::npos)
                break;
            start = comma + 1;
        }
        if (fields.size() < 2)
            continue;

        const std::string detail = normalize_texture_name(fields[0]);
        if (detail.empty())
            continue;

        char* number_end = nullptr;
        /* Older ppu-g++ libstdc++ lacks std::strtof; strtod is present and the
         * table's values (1..144, 6 decimals) fit a float exactly enough. */
        const float scale = static_cast<float>(std::strtod(fields[1].c_str(), &number_end));
        if (number_end == fields[1].c_str() || !std::isfinite(scale) || scale <= 0.0f)
            continue;

        const std::string usage = fields.size() >= 3 ? fields[2] : std::string();
        if (!contains_ci(usage, "diffuse"))
            continue;

        DetailAssociation association;
        association.detail = detail;
        association.scale = scale;
        out[key] = association;
    }

    if (!saw_section)
    {
        if (error != nullptr)
            *error = "no [association] section";
        return false;
    }
    if (out.empty())
    {
        if (error != nullptr)
            *error = "[association] has no diffuse detail entries";
        return false;
    }
    return true;
}
bool starts_with_ci(const char* name, const char* prefix)
{
    if (!name || !prefix)
        return false;

    for (; *prefix != '\0'; ++name, ++prefix)
    {
        if (*name == '\0')
            return false;
        const char c = (*name >= 'A' && *name <= 'Z') ? (char)(*name - 'A' + 'a') : *name;
        if (c != *prefix)
            return false;
    }
    return true;
}

bool is_lightmap_name(const char* name)
{
    return starts_with_ci(name, "lmap#");
}

bool split_shader_entry(const std::string& entry, std::string& shader, std::vector<std::string>& textures)
{
    textures.clear();

    const std::size_t slash = entry.find('/');
    if (slash == std::string::npos)
    {
        shader = entry;
        return false;
    }

    shader = entry.substr(0, slash);
    const std::string list = entry.substr(slash + 1);
    std::size_t start = 0;
    for (;;)
    {
        const std::size_t comma = list.find(',', start);
        const std::string texture = list.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
        if (!texture.empty())
            textures.push_back(texture);
        if (comma == std::string::npos)
            break;
        start = comma + 1;
    }
    return true;
}

std::string base_texture_name(const std::string& entry)
{
    std::string shader;
    std::vector<std::string> textures;
    if (!split_shader_entry(entry, shader, textures))
        return std::string();

    for (const std::string& texture : textures)
    {
        if (!is_lightmap_name(texture.c_str()))
            return texture;
    }
    return std::string();
}

void texture_path_for(const std::string& name, const char* level_dir, std::string& alias, std::string& path)
{
    path = name;
    path += ".dds";

    if (is_lightmap_name(name.c_str()))
    {
        alias = "$game_levels$";
        path = std::string(level_dir ? level_dir : "") + "\\" + path;
    }
    else
    {
        alias = "$game_textures$";
    }
}

} // namespace ps3geom
