#pragma once
// Linetype definitions to and from a DWG's LTYPE table and the GoSurvey document payload (issue #1624).

#include <GoSurvey/Document/Linetype.hpp>

#include <functional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

struct _dwg_struct;

/// Every patterned linetype in \p dwg. \p text decodes one of its strings.
std::vector<CadLinetypeDef> DwgReadLinetypes(_dwg_struct* dwg, const std::function<std::string(char*)>& text);
/// Give the LTYPE record \p ltype (a `Dwg_Object_LTYPE*`) its dashes, embedded text/shape flags, and strings area.
void DwgWriteLinetypePattern(_dwg_struct* dwg, void* ltype, const CadLinetypeDef& def);

void LinetypesToJson(const std::vector<CadLinetypeDef>& defs, nlohmann::json* out);
std::vector<CadLinetypeDef> LinetypesFromJson(const nlohmann::json& in);
