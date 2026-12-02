#include <iostream>
#include <fstream>
#include <stdexcept>
#include <cstdlib>   // free
#include <cstring>   // memcpy
#include "sys_fileio.h"
#include "sys_log.h"

// -----------------------------------------------------------------------------
// loadRom (ZIP version)
// Returns 1 on success, 0 on failure.
// If size <= 0, copies the entire extracted entry.
// If size > 0, requires the entry to be at least `size` bytes and copies exactly `size`.
// -----------------------------------------------------------------------------
int loadRom(unsigned char* image, const char* zipname, const char* filename, int addr, int size)
{
    if (!image || !zipname || !filename)
    {
        LOG_INFO("loadRom(zip): invalid args image=%p zip=%s file=%s",
            image,
            zipname ? zipname : "(null)",
            filename ? filename : "(null)");
        return 0;
    }

    if (addr < 0)
    {
        LOG_INFO("loadRom(zip): invalid addr %d for %s in %s", addr, filename, zipname);
        return 0;
    }

    unsigned char* buf = loadZip(zipname, filename);
    if (!buf)
    {
        LOG_INFO("loadRom(zip): failed to load %s from %s", filename, zipname);
        return 0;
    }

    const size_t zsize = getLastZSize();
    if (zsize == 0)
    {
        LOG_INFO("loadRom(zip): zip entry %s in %s has zero size", filename, zipname);
        free(buf);
        return 0;
    }

    size_t toCopy = 0;

    // If caller passed size<=0, treat it as "copy the whole entry".
    if (size <= 0)
    {
        toCopy = zsize;
    }
    else
    {
        const size_t requested = (size_t)size;

        // Strict: don't partially copy if the entry is too small.
        if (zsize < requested)
        {
            LOG_INFO("loadRom(zip): size mismatch (too small) for %s in %s (requested %zu, zip %zu) - FAIL",
                filename, zipname, requested, zsize);
            free(buf);
            return 0;
        }

        if (zsize > requested)
        {
            LOG_INFO("loadRom(zip): zip entry %s in %s is larger than requested (requested %zu, zip %zu) - truncating",
                filename, zipname, requested, zsize);
        }

        toCopy = requested;
    }

    memcpy(image + addr, buf, toCopy);
    free(buf);
    return 1;
}

// -----------------------------------------------------------------------------
// loadRom (file version)
// Returns 1 on success, 0 on failure.
// If size <= 0, reads the entire file.
// If size > 0, reads exactly `size` bytes (fails if file is shorter).
// -----------------------------------------------------------------------------
int loadRom(unsigned char* image, const char* filename, int addr, int size)
{
    if (!image || !filename)
    {
        LOG_INFO("loadRom(file): invalid args image=%p file=%s",
            image, filename ? filename : "(null)");
        return 0;
    }

    if (addr < 0)
    {
        LOG_INFO("loadRom(file): invalid addr %d for %s", addr, filename);
        return 0;
    }

    std::ifstream file(filename, std::ios::binary);
    if (!file)
    {
        LOG_INFO("File Not found %s", filename);
        return 0;
    }

    // Determine how many bytes to read.
    std::streamsize toRead = 0;

    if (size <= 0)
    {
        file.seekg(0, std::ios::end);
        std::streampos endPos = file.tellg();
        if (endPos <= 0)
        {
            LOG_INFO("loadRom(file): file %s has zero size", filename);
            return 0;
        }
        file.seekg(0, std::ios::beg);
        toRead = (std::streamsize)endPos;
    }
    else
    {
        toRead = (std::streamsize)size;

        // If file is smaller than requested, fail (don't partially fill ROM).
        file.seekg(0, std::ios::end);
        std::streampos endPos = file.tellg();
        file.seekg(0, std::ios::beg);

        if (endPos < toRead)
        {
            LOG_INFO("loadRom(file): size mismatch (too small) for %s (requested %d, file %d) - FAIL",
                filename, (int)toRead, (int)endPos);
            return 0;
        }

        if (endPos > toRead)
        {
            LOG_INFO("loadRom(file): file %s larger than requested (requested %d, file %d) - truncating",
                filename, (int)toRead, (int)endPos);
        }
    }

    file.read(reinterpret_cast<char*>(image + addr), toRead);

    if (!file || file.gcount() != toRead)
    {
        LOG_INFO("Error reading from file %s (requested %d, got %d)",
            filename, (int)toRead, (int)file.gcount());
        return 0;
    }

    return 1;
}
