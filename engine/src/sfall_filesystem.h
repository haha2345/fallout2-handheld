#ifndef SFALL_FILESYSTEM_H
#define SFALL_FILESYSTEM_H

#include <stddef.h>
#include <stdint.h>

#include <vector>

namespace fallout {

int sfallFileSystemCreate(const char* path, int size);
int sfallFileSystemCopy(const char* path, const char* source);
int sfallFileSystemFind(const char* path);
void sfallFileSystemDelete(int id);
void sfallFileSystemReset();

int sfallFileSystemSize(int id);
int sfallFileSystemPos(int id);
void sfallFileSystemSeek(int id, int pos);
void sfallFileSystemResize(int id, int size);

int sfallFileSystemReadByte(int id);
int sfallFileSystemReadShort(int id);
int sfallFileSystemReadInt(int id);
float sfallFileSystemReadFloat(int id);

void sfallFileSystemWriteByte(int id, int data);
void sfallFileSystemWriteShort(int id, int data);
void sfallFileSystemWriteInt(int id, int data);
void sfallFileSystemWriteFloat(int id, float data);
void sfallFileSystemWriteString(int id, const char* data);
void sfallFileSystemWriteBString(int id, const char* data);

bool sfallFileSystemGetModifiedData(const char* path, std::vector<uint8_t>* outData);
bool sfallFileSystemResolveAlias(const char* path, char* resolvedPath, size_t resolvedPathSize);

} // namespace fallout

#endif // SFALL_FILESYSTEM_H
