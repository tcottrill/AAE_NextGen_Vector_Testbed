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

#pragma once

#ifndef FILEIO_H
#define FILEIO_H

#include <string>
#include <cstdint>

// Get Current Directory
std::wstring getCurrentDirectoryW();
std::string getCurrentDirectory();

// Path Management
bool DirectoryExists(const char* dirName);
bool fileExistsReadable(const char* filename); // No need to be `static` in header

// Get information on last file operation
size_t getLastFileSize();
int getFileSize(FILE* input);

// Get information on last compression operation
size_t getLastZSize();

// Load/Save File
uint8_t* loadFile(const std::string& filename);
uint8_t* loadFile(const char* filename);
bool saveFile(const char* filename, const unsigned char* buf, int size);

// Load/Save Zip
unsigned char* loadZip(const char* archname, const char* filename);
bool saveZip(const char* archname, const char* filename, const unsigned char* data);

// File Manipulation
void replaceExtension(std::string& str, const std::string& rep);
std::string getBaseName(const std::string& path);
std::string removeExtension(const std::string& filename);

#endif
