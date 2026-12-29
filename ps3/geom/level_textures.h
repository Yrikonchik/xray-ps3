/*
 * Level texture names: which textures a level's shader table references, and
 * where each one lives in the game tree.
 *
 * `level` stores one string per shader, in the form
 * "shader_name/texture_a,texture_b,..." (r2_loader.cpp splits it at the '/';
 * the list is comma separated). For the R1-era content this game ships, the
 * first name is the diffuse texture, names starting with "lmap#" are the
 * level's own lightmap pages, and any further name is a second map (the
 * terrain shader names a "terrain\terrain_escape_lm" that this rule does not
 * resolve yet - see docs/ps3/log/2026-10.md).
 *
 * The rules are here rather than in the probes because both ps3/textest and
 * the demo need them, and because they are pure string work that a host test
 * can check. xrCore-free, like the rest of ps3geom.
 */

#ifndef PS3GEOM_LEVEL_TEXTURES_H
#define PS3GEOM_LEVEL_TEXTURES_H

#include <cstddef>
#include <map>
#include <string>
#include <vector>

namespace ps3geom
{
// Case-insensitive prefix test. Archive paths arrive with either separator and
// the game writes texture names in lower case, so a plain byte compare is not
// enough for names that came from different sources.
bool starts_with_ci(const char* name, const char* prefix);

// True for a lightmap name ("lmap#2_1"). Those live in the level's own folder,
// everything else in the shared texture tree.
bool is_lightmap_name(const char* name);

// Splits "shader/a,b,c" at the '/' and then the list at ','. Returns false when
// the entry carries no texture list (legal: the engine has shaders without
// one), in which case `shader` is the whole entry and `textures` is empty.
bool split_shader_entry(const std::string& entry, std::string& shader, std::vector<std::string>& textures);

// The diffuse texture of a shader entry: the first name that is not a lightmap.
// Empty when the entry names none.
std::string base_texture_name(const std::string& entry);

// Where a shader texture name resolves to. `level_dir` is the level's folder
// name ("l01_escape"), used for lightmaps. Fills `alias` with the fsgame alias
// to open it under ("$game_textures$" or "$game_levels$") and `path` with the
// relative path including the ".dds" extension. Both aliases come from
// res/fsgame.ltx.
void texture_path_for(const std::string& name, const char* level_dir, std::string& alias, std::string& path);

// One diffuse-detail association from a textures.ltx [association] entry:
// `detail` is the detail map name (normalized, no extension) and `scale` is
// the .thm / ltx detail_scale (the R1 dt_params.xy value).
struct DetailAssociation
{
    std::string detail;
    float scale = 1.0f;
};

// Normalizes a texture name for map lookup: ASCII lower case, '/' becomes '\',
// and a trailing ".dds" is removed. Level shader entries and textures.ltx keys
// arrive with different separator/case conventions, so both sides use this.
std::string normalize_texture_name(const std::string& name);

// Parses the [association] section of a textures.ltx file (the text form the
// engine loads through CTextureDescrMngr::LoadLTX). Only entries with
// `usage[diffuse]` or `usage[diffuse_or_bump]` are kept: bump-only detail is
// not used by the demo's R1 level pass. Keys and detail names are normalized
// with normalize_texture_name(). Malformed lines are skipped; returns false
// with an error only when no [association] section exists or nothing usable
// was found.
bool parse_detail_associations(const char* data, std::size_t size,
    std::map<std::string, DetailAssociation>& out, std::string* error = nullptr);

} // namespace ps3geom

#endif // PS3GEOM_LEVEL_TEXTURES_H
