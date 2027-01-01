#include "level_material.h"

namespace ps3render
{
namespace
{
bool starts_with(const std::string& text, const char* prefix)
{
    const std::size_t length = std::char_traits<char>::length(prefix);
    return text.size() >= length && text.compare(0, length, prefix) == 0;
}
} // namespace

LevelMaterial classify_level_material(const std::string& shader_entry)
{
    std::string name = shader_entry;
    const std::size_t slash = name.find('/');
    if (slash != std::string::npos)
        name.resize(slash);
    for (char& c : name)
    {
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
        else if (c == '/')
            c = '\\';
    }

    LevelMaterial material;
    material.alpha_test = starts_with(name, "flora\\") ||
        name.find("aref") != std::string::npos;

    if (starts_with(name, "def_shaders\\def_trans") ||
        starts_with(name, "def_shaders\\def_refl_trans"))
    {
        material.blend = LevelBlend::alpha;
        material.strict_sort = true;
    }
    else if (starts_with(name, "effects\\wallmarkblend"))
    {
        material.blend = LevelBlend::alpha;
    }
    else if (starts_with(name, "effects\\lightplanes"))
    {
        material.blend = LevelBlend::add;
        material.fog = false;
    }
    else if (starts_with(name, "effects\\wallmarkmult"))
    {
        material.blend = LevelBlend::multiply;
    }
    return material;
}

const char* level_blend_name(LevelBlend blend)
{
    switch (blend)
    {
    case LevelBlend::opaque: return "opaque";
    case LevelBlend::alpha: return "alpha";
    case LevelBlend::add: return "add";
    case LevelBlend::multiply: return "multiply";
    }
    return "?";
}
} // namespace ps3render
