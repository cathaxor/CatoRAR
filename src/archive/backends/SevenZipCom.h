#pragma once

// Minimal clean COM ABI declarations for dynamically loading LGPL-2.1 7z.dll.
// Derived from the public documented 7-Zip SDK COM interface specification.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <objbase.h>
#include <oleauto.h>
#include <cstdint>

namespace catorar::sz {

// Base GUID: {23170F69-40C1-278A-0000-000000xx0000}
inline GUID makeInterfaceGuid(uint8_t group, uint8_t subId) {
    GUID g{};
    g.Data1 = 0x23170F69;
    g.Data2 = 0x40C1;
    g.Data3 = 0x278A;
    g.Data4[0] = 0x00;
    g.Data4[1] = 0x00;
    g.Data4[2] = 0x00;
    g.Data4[3] = group;
    g.Data4[4] = 0x00;
    g.Data4[5] = subId;
    g.Data4[6] = 0x00;
    g.Data4[7] = 0x00;
    return g;
}

inline const GUID kIID_IProgress              = makeInterfaceGuid(0x00, 0x05);
inline const GUID kIID_ISequentialInStream    = makeInterfaceGuid(0x03, 0x01);
inline const GUID kIID_ISequentialOutStream   = makeInterfaceGuid(0x03, 0x02);
inline const GUID kIID_IInStream              = makeInterfaceGuid(0x03, 0x03);
inline const GUID kIID_IOutStream             = makeInterfaceGuid(0x03, 0x04);
inline const GUID kIID_IStreamGetSize         = makeInterfaceGuid(0x03, 0x06);
inline const GUID kIID_ICryptoGetTextPassword = makeInterfaceGuid(0x05, 0x10);
inline const GUID kIID_ICryptoGetTextPassword2= makeInterfaceGuid(0x05, 0x11);
inline const GUID kIID_IArchiveOpenCallback   = makeInterfaceGuid(0x06, 0x10);
inline const GUID kIID_IArchiveExtractCallback= makeInterfaceGuid(0x06, 0x20);
inline const GUID kIID_IArchiveOpenVolumeCallback = makeInterfaceGuid(0x06, 0x30);
inline const GUID kIID_IInArchive             = makeInterfaceGuid(0x06, 0x60);
inline const GUID kIID_IArchiveUpdateCallback = makeInterfaceGuid(0x06, 0x80);
inline const GUID kIID_IArchiveUpdateCallback2= makeInterfaceGuid(0x06, 0x82);
inline const GUID kIID_IOutArchive            = makeInterfaceGuid(0x06, 0xA0);
inline const GUID kIID_ISetProperties         = makeInterfaceGuid(0x06, 0x03);

enum ArchivePropId : PROPID {
    kpidNoProperty = 0,
    kpidMainSubfile = 1,
    kpidHandlerItemIndex = 2,
    kpidPath = 3,
    kpidName = 4,
    kpidExtension = 5,
    kpidIsDir = 6,
    kpidSize = 7,
    kpidPackSize = 8,
    kpidAttrib = 9,
    kpidCTime = 10,
    kpidATime = 11,
    kpidMTime = 12,
    kpidSolid = 13,
    kpidCommented = 14,
    kpidEncrypted = 15,
    kpidSplitBefore = 16,
    kpidSplitAfter = 17,
    kpidDictionarySize = 18,
    kpidCRC = 19,
    kpidType = 20,
    kpidIsAnti = 21,
    kpidMethod = 22,
    kpidHostOS = 23,
    kpidFileSystem = 24,
    kpidUser = 25,
    kpidGroup = 26,
    kpidBlock = 27,
    kpidComment = 28,
    kpidPosition = 29,
    kpidPrefix = 30,
    kpidNumSubDirs = 31,
    kpidNumSubFiles = 32,
    kpidUnpackVer = 33,
    kpidVolume = 34,
    kpidIsVolume = 35,
    kpidOffset = 36,
    kpidLinks = 37,
    kpidNumBlocks = 38,
    kpidNumVolumes = 39,
    kpidTimeType = 40,
    kpidBit64 = 41,
    kpidBigEndian = 42,
    kpidCpu = 43,
    kpidPhySize = 44,
    kpidHeadersSize = 45,
    kpidChecksum = 46,
    kpidCharacts = 47,
    kpidVa = 48,
    kpidId = 49,
    kpidShortName = 50,
    kpidCreatorApp = 51,
    kpidSectorSize = 52,
    kpidPosixAttrib = 53,
    kpidSymLink = 54,
    kpidError = 55,
    kpidTotalSize = 56,
    kpidFreeSpace = 57,
    kpidClusterSize = 58,
    kpidVolumeName = 59,
    kpidLocalName = 60,
    kpidProvider = 61,
    kpidNtSecure = 62,
    kpidIsAltStream = 63,
    kpidIsAux = 64,
    kpidIsDeleted = 65,
    kpidIsTree = 66
};

enum HandlerPropId : PROPID {
    kHandlerName = 0,
    kHandlerClassID = 1,
    kHandlerExtension = 2,
    kHandlerAddExtension = 3,
    kHandlerUpdate = 4,
    kHandlerKeepName = 5,
    kHandlerSignature = 6,
    kHandlerMultiSignature = 7,
    kHandlerSignatureOffset = 8,
    kHandlerAltStreams = 9,
    kHandlerNtSecure = 10,
    kHandlerFlags = 11
};

enum AskMode : INT32 {
    kExtract = 0,
    kTest = 1,
    kSkip = 2
};

enum OperationResult : INT32 {
    kOK = 0,
    kUnsupportedMethod = 1,
    kDataError = 2,
    kCRCError = 3,
    kUnavailable = 4,
    kUnexpectedEnd = 5,
    kDataAfterEnd = 6,
    kIsNotArc = 7,
    kHeadersError = 8,
    kWrongPassword = 9
};

struct IProgress : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE SetTotal(UINT64 total) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetCompleted(const UINT64* completeValue) = 0;
};

struct ISequentialInStream : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Read(void* data, UINT32 size, UINT32* processedSize) = 0;
};

struct ISequentialOutStream : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Write(const void* data, UINT32 size, UINT32* processedSize) = 0;
};

struct IInStream : public ISequentialInStream {
    virtual HRESULT STDMETHODCALLTYPE Seek(INT64 offset, UINT32 seekOrigin, UINT64* newPosition) = 0;
};

struct IOutStream : public ISequentialOutStream {
    virtual HRESULT STDMETHODCALLTYPE Seek(INT64 offset, UINT32 seekOrigin, UINT64* newPosition) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetSize(UINT64 newSize) = 0;
};

struct IArchiveOpenCallback : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE SetTotal(const UINT64* files, const UINT64* bytes) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetCompleted(const UINT64* files, const UINT64* bytes) = 0;
};

struct IArchiveOpenVolumeCallback : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetProperty(PROPID propID, PROPVARIANT* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetStream(const wchar_t* name, IInStream** inStream) = 0;
};

struct IArchiveExtractCallback : public IProgress {
    virtual HRESULT STDMETHODCALLTYPE GetStream(UINT32 index, ISequentialOutStream** outStream, INT32 askExtractMode) = 0;
    virtual HRESULT STDMETHODCALLTYPE PrepareOperation(INT32 askExtractMode) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetOperationResult(INT32 opRes) = 0;
};

struct ICryptoGetTextPassword : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE CryptoGetTextPassword(BSTR* password) = 0;
};

struct ICryptoGetTextPassword2 : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE CryptoGetTextPassword2(INT32* passwordIsDefined, BSTR* password) = 0;
};

struct ISetProperties : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE SetProperties(const wchar_t* const* names, const PROPVARIANT* values, UINT32 numProps) = 0;
};

struct IInArchive : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Open(IInStream* stream, const UINT64* maxCheckStartPosition, IArchiveOpenCallback* openCallback) = 0;
    virtual HRESULT STDMETHODCALLTYPE Close() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetNumberOfItems(UINT32* numItems) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetProperty(UINT32 index, PROPID propID, PROPVARIANT* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE Extract(const UINT32* indices, UINT32 numItems, INT32 testMode, IArchiveExtractCallback* extractCallback) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetArchiveProperty(PROPID propID, PROPVARIANT* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetNumberOfProperties(UINT32* numProps) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPropertyInfo(UINT32 index, BSTR* name, PROPID* propID, VARTYPE* varType) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetNumberOfArchiveProperties(UINT32* numProps) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetArchivePropertyInfo(UINT32 index, BSTR* name, PROPID* propID, VARTYPE* varType) = 0;
};

struct IArchiveUpdateCallback : public IProgress {
    virtual HRESULT STDMETHODCALLTYPE GetUpdateItemInfo(UINT32 index, INT32* newData, INT32* newProps, UINT32* indexInArchive) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetProperty(UINT32 index, PROPID propID, PROPVARIANT* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetStream(UINT32 index, ISequentialInStream** inStream) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetOperationResult(INT32 operationResult) = 0;
};

struct IArchiveUpdateCallback2 : public IArchiveUpdateCallback {
    virtual HRESULT STDMETHODCALLTYPE GetVolumeSize(UINT32 index, UINT64* size) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetVolumeStream(UINT32 index, ISequentialOutStream** volumeStream) = 0;
};

struct IOutArchive : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE UpdateItems(ISequentialOutStream* outStream, UINT32 numItems, IArchiveUpdateCallback* updateCallback) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetFileTimeType(UINT32* type) = 0;
};

using FnCreateObject = HRESULT(WINAPI*)(const GUID* clsID, const GUID* iid, void** outObject);
using FnGetNumberOfFormats = HRESULT(WINAPI*)(UINT32* numFormats);
using FnGetHandlerProperty2 = HRESULT(WINAPI*)(UINT32 formatIndex, PROPID propID, PROPVARIANT* value);

} // namespace catorar::sz
