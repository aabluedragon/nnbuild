#pragma once

#include "nnbskinvoice.h"
#include "../../glue/nnbzipread.h"

// The importer, template packer and live player list all read the same
// files and compute the same skin identity. No scripts or arbitrary
// filenames from the archive ever become game resources.
namespace nnbvoice {

struct File
{
    std::string name, data;
};

struct Clip
{
    nnbzip::ArchiveEntry source;
    std::string name;
    std::string data;
    NNB_SkinCue cue;
    int rate = 0;
};

struct Pack
{
    bool oneLiners = true, configured = false;
    uint32_t central = 0;
    std::vector<Clip> clips;

    char const *readFolder(std::string const &folder);
    char const *readZip(std::istream &input, std::vector<nnbzip::ArchiveEntry> const &entries, uint32_t directory);
    uint32_t key(uint32_t art) const;
    void append(std::vector<File> &files);

private:
    uint32_t bytes = 0;
    char const *add(std::istream *input, std::string const &folder, nnbzip::ArchiveEntry entry);
};

uint32_t install(int index, char const *path, bool zipped, uint32_t art);
char const *description(int index);

} // namespace nnbvoice
