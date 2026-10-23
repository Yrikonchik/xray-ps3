#include "level_textures.h"

#include <cstddef>

namespace ps3geom
{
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
