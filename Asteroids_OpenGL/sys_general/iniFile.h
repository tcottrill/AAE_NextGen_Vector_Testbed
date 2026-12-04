// -----------------------------------------------------------------------------
// Game Engine Alpha - Generic Module
// Generic component or utility file for the Game Engine Alpha project. This
// file may contain helpers, shared utilities, or subsystems that integrate
// seamlessly with the engine's rendering, audio, and gameplay frameworks.
//
// Integration:
//   This library is part of the **Game Engine Alpha** project and is tightly
//   integrated with its texture management, logging, and math utility systems.
//
// Usage:
//   Include this module where needed. It is designed to work as a building block
//   for engine subsystems such as rendering, input, audio, or game logic.
//
// License:
//   This program is free software: you can redistribute it and/or modify
//   it under the terms of the GNU General Public License as published by
//   the Free Software Foundation, either version 3 of the License, or
//   (at your option) any later version.
//
//   This program is distributed in the hope that it will be useful,
//   but WITHOUT ANY WARRANTY; without even the implied warranty of
//   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
//   GNU General Public License for more details.
//
//   You should have received a copy of the GNU General Public License
//   along with this program. If not, see <https://www.gnu.org/licenses/>.
//
// -----------------------------------------------------------------------------

#ifndef INI_H
#define INI_H

#include <string>
#include <utility>
#include <vector>

void SetIniFile(const char* szFileName);
// The file SetIniFile last opened (to switch back to it after a brief switch).
const char* GetIniFile();
// The open file's section names, and one section's key/value pairs.
std::vector<std::string> get_config_sections();
std::vector<std::pair<std::string, std::string>> get_config_section(const std::string& section);

int   get_config_int(const char* szSection, const char* szKey, int iDefaultValue);
float get_config_float(const char* szSection, const char* szKey, float fltDefaultValue);
bool  get_config_bool(const char* szSection, const char* szKey, bool bolDefaultValue);
char* get_config_string(const char* szSection, const char* szKey, const char* szDefaultValue); // Caller must free()

void set_config_int(const char* szSection, const char* szKey, int iValue);
void set_config_float(const char* szSection, const char* szKey, float fltValue);
void set_config_bool(const char* szSection, const char* szKey, bool bolValue);
void set_config_string(const char* szSection, const char* szKey, const char* szValue);

// std string overloads

int   get_config_int(const std::string& section, const std::string& key, int defaultValue);
float get_config_float(const std::string& section, const std::string& key, float defaultValue);
bool  get_config_bool(const std::string& section, const std::string& key, bool defaultValue);
std::string get_config_string(const std::string& section, const std::string& key, const std::string& defaultValue);

void set_config_int(const std::string& section, const std::string& key, int value);
void set_config_float(const std::string& section, const std::string& key, float value);
void set_config_bool(const std::string& section, const std::string& key, bool value);
void set_config_string(const std::string& section, const std::string& key, const std::string& value);
#endif // INI_H