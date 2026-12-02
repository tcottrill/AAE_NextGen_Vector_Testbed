#pragma once

int loadRom(unsigned char* image, const char* filename, int addr, int size);
int loadRom(unsigned char* image, const char* zipname, const char* filename, int addr, int size);