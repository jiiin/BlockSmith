// Shapes library: built-in categories plus the user's own folders on disk.
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "doc.h"

struct LibItem {
  std::string name;
  std::string key;                 // stable id, used for favorites and thumbnails
  std::function<Object()> make;    // built-in items
  std::wstring path;               // user items (.bsm / .stl / .obj)
  long long stamp = 0;             // user items: last-write time, for thumbnail refresh
};

struct LibCategory {
  std::string name;
  std::string icon;                // short glyph shown in the menu
  std::vector<LibItem> items;
  bool user = false;
  std::wstring dir;                // user folders
};

// Built-in categories (built once).
const std::vector<LibCategory>& BuiltinLibrary();

// %LOCALAPPDATA%\BlockSmith\Library (or $BLOCKSMITH_DATA\Library); created if missing.
std::wstring LibraryRoot();
// One category per sub-folder of the library root. Creates "My Shapes" if there are none.
std::vector<LibCategory> ScanUserFolders();

// Creates the object for an item. User files: .bsm (several shapes become one group) or a mesh.
bool MakeLibraryObject(const LibItem& it, Object& out, std::string& err);

// Saves objects as a library item (moved so they sit centred on the origin).
bool SaveToLibrary(const std::vector<Object>& objs, const std::wstring& folder, const std::string& name,
                   std::string& err);
// Copies mesh/project files into a folder. Returns how many were copied.
int ImportIntoLibrary(const std::vector<std::wstring>& files, const std::wstring& folder, std::string& err);

bool CreateLibraryFolder(const std::string& name, std::string& err);
bool RenameLibraryPath(const std::wstring& from, const std::string& newName, std::string& err);
bool RecyclePath(const std::wstring& path);  // to the Recycle Bin

// Favorites (item keys), stored in the library root.
std::vector<std::string>& Favorites();
bool IsFavorite(const std::string& key);
void ToggleFavorite(const std::string& key);

std::wstring Widen(const std::string& s);
std::string Narrow(const std::wstring& s);
