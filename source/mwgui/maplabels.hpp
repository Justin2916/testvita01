#pragma once
// The world map's places, each a marker sized by how many exterior cells carry its name (OpenMW's global map: the more
// cells a place covers, the bigger its marker): mapwindow.cpp's drawMapView, and tools/test/native/maplabels_check.cpp
//
// Until #35 each place's name was compared with every cell's, a lower-case copy of both made each time: some hundreds of
// places by some thousands of cells, ~0.6 s of the Vita's in the corner map's first drawing after every load. Now the
// exterior cells' names are counted once (lower-cased as before) and each place looks its own up. The counts are the
// same by construction: a place's is the number of exterior cells whose lowered name equals its lowered text, either way
// (the same lower, the same std::string equality; names that only differ in case, an empty name, interiors of the same
// name, cells from any plugin or mod, places of the same name are all counted alike). mapcheck works out both on the
// Vita and logs any difference
#include <string>
#include <unordered_map>
#include <vector>

// labels: items with .text; cells: items with .interior and .name (anything a std::string is made from); low: the
// lower-casing the counts compare with (the game's lower, mwworld/esmstore.cpp)
template <class Labels, class Cells, class Lower>
std::vector<int> mapLabelCellCounts(const Labels& labels, const Cells& cells, Lower low)
{
	std::unordered_map<std::string, int> byName;
	byName.reserve(cells.size());
	for (const auto& c : cells)
		if (!c.interior)
			byName[low(std::string(c.name))]++;
	std::vector<int> out(labels.size(), 0);
	for (size_t k = 0; k < labels.size(); k++)
	{
		auto it = byName.find(low(labels[k].text));
		if (it != byName.end())
			out[k] = it->second;
	}
	return out;
}

// The count as it was before #35 (mapcheck's and the PC check's reference): every place against every cell
template <class Labels, class Cells, class Lower>
std::vector<int> mapLabelCellCountsBefore35(const Labels& labels, const Cells& cells, Lower low)
{
	std::vector<int> out(labels.size(), 0);
	for (size_t k = 0; k < labels.size(); k++)
		for (const auto& c : cells)
			out[k] += !c.interior && low(std::string(c.name)) == low(labels[k].text);
	return out;
}
