// icuuc.dll for Wine and Proton only.
//
// Qt 6.12's Qt6Core.dll imports ICU's converters from icuuc.dll, which Windows
// 10 1903 and later ship in System32 (a forwarder to icu.dll). Wine 10 has no
// ICU at all, so Wine refused to load Qt6Core and MO2 ended before its first
// line, without a log. Proton does ship ICU in its prefix.
//
// This library stands beside MO2, so the loader takes it before the system's.
// Each function passes the call on to the system's icuuc.dll when the prefix
// has one (Proton): nothing is lost there. Without one (Wine 10) it has no
// converters: ucnv_open fails as ICU fails for a name it does not know, and Qt
// keeps its own codecs (UTF-8, UTF-16, UTF-32, Latin-1 and the system code
// page); only the encodings ICU alone knows (Shift-JIS by name, for instance)
// are missing then.
//
// The release puts it in vcruntime-wine\, which nothing loads from on Windows;
// the setup copies that folder's DLLs beside ModOrganizer.exe and in dlls\ only
// under Wine. Written for MO2 Revamped, not taken from ICU.

#include <windows.h>

#include <cstdint>
#include <string>

extern "C" {

struct UConverter;
struct UConverterToUnicodeArgs;
struct UConverterFromUnicodeArgs;
using UChar      = char16_t;
using UChar32    = std::int32_t;
using UBool      = std::int8_t;
using UErrorCode = int;

using UConverterToUCallback   = void (*)(const void*, UConverterToUnicodeArgs*,
                                         const char*, std::int32_t, int, UErrorCode*);
using UConverterFromUCallback = void (*)(const void*, UConverterFromUnicodeArgs*,
                                         const UChar*, std::int32_t, UChar32, int,
                                         UErrorCode*);

}  // extern "C"

namespace
{
// ICU's answer when the data of a converter cannot be found
constexpr UErrorCode U_FILE_ACCESS_ERROR = 4;
// ICU's answer for an argument it cannot use (no converter here)
constexpr UErrorCode U_ILLEGAL_ARGUMENT_ERROR = 1;

// ICU leaves a call alone when an earlier one already failed
void fail(UErrorCode* status, UErrorCode code)
{
  if (status != nullptr && *status <= 0) {
    *status = code;
  }
}

// the prefix's own icuuc.dll (Proton has ICU), never this file; loaded on the
// first call, not in DllMain
HMODULE systemIcu()
{
  static const HMODULE module = [] {
    wchar_t folder[MAX_PATH];
    const UINT length = GetSystemDirectoryW(folder, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
      return HMODULE(nullptr);
    }
    const std::wstring path = std::wstring(folder, length) + L"\\icuuc.dll";
    HMODULE found           = LoadLibraryExW(path.c_str(), nullptr, 0);

    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                           GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&systemIcu), &self);
    return found == self ? HMODULE(nullptr) : found;
  }();
  return module;
}

template <class Function>
Function systemFunction(const char* name)
{
  HMODULE icu = systemIcu();
  return icu == nullptr ? nullptr
                        : reinterpret_cast<Function>(GetProcAddress(icu, name));
}
}  // namespace

// the system's function of that name when there is one, resolved once
#define MO2R_SYSTEM(name)                                                             \
  static const auto system = systemFunction<decltype(&name)>(#name);                  \
  if (system != nullptr)

extern "C" {

__declspec(dllexport) UConverter* ucnv_open(const char* name, UErrorCode* status)
{
  MO2R_SYSTEM(ucnv_open) return system(name, status);
  fail(status, U_FILE_ACCESS_ERROR);
  return nullptr;
}

__declspec(dllexport) void ucnv_close(UConverter* converter)
{
  MO2R_SYSTEM(ucnv_close) system(converter);
}

__declspec(dllexport) void ucnv_reset(UConverter* converter)
{
  MO2R_SYSTEM(ucnv_reset) system(converter);
}

__declspec(dllexport) std::int8_t ucnv_getMaxCharSize(const UConverter* converter)
{
  MO2R_SYSTEM(ucnv_getMaxCharSize) return system(converter);
  return 1;
}

__declspec(dllexport) const char* ucnv_getName(const UConverter* converter,
                                               UErrorCode* status)
{
  MO2R_SYSTEM(ucnv_getName) return system(converter, status);
  fail(status, U_ILLEGAL_ARGUMENT_ERROR);
  return nullptr;
}

__declspec(dllexport) void ucnv_getToUCallBack(const UConverter* converter,
                                               UConverterToUCallback* action,
                                               const void** context)
{
  MO2R_SYSTEM(ucnv_getToUCallBack) return system(converter, action, context);
  if (action != nullptr) {
    *action = nullptr;
  }
  if (context != nullptr) {
    *context = nullptr;
  }
}

__declspec(dllexport) void ucnv_getFromUCallBack(const UConverter* converter,
                                                 UConverterFromUCallback* action,
                                                 const void** context)
{
  MO2R_SYSTEM(ucnv_getFromUCallBack) return system(converter, action, context);
  if (action != nullptr) {
    *action = nullptr;
  }
  if (context != nullptr) {
    *context = nullptr;
  }
}

__declspec(dllexport) void ucnv_setToUCallBack(UConverter* converter,
                                               UConverterToUCallback action,
                                               const void* context,
                                               UConverterToUCallback* old,
                                               const void** oldContext,
                                               UErrorCode* status)
{
  MO2R_SYSTEM(ucnv_setToUCallBack)
  return system(converter, action, context, old, oldContext, status);
  ucnv_getToUCallBack(nullptr, old, oldContext);
  fail(status, U_ILLEGAL_ARGUMENT_ERROR);
}

__declspec(dllexport) void ucnv_setFromUCallBack(UConverter* converter,
                                                 UConverterFromUCallback action,
                                                 const void* context,
                                                 UConverterFromUCallback* old,
                                                 const void** oldContext,
                                                 UErrorCode* status)
{
  MO2R_SYSTEM(ucnv_setFromUCallBack)
  return system(converter, action, context, old, oldContext, status);
  ucnv_getFromUCallBack(nullptr, old, oldContext);
  fail(status, U_ILLEGAL_ARGUMENT_ERROR);
}

// the substitute callbacks: Qt passes their addresses to the setters above, so
// with the system's ICU they must be the system's own
__declspec(dllexport) void UCNV_TO_U_CALLBACK_SUBSTITUTE(const void* context,
                                                         UConverterToUnicodeArgs* args,
                                                         const char* units,
                                                         std::int32_t length, int reason,
                                                         UErrorCode* status)
{
  MO2R_SYSTEM(UCNV_TO_U_CALLBACK_SUBSTITUTE)
  system(context, args, units, length, reason, status);
}

__declspec(dllexport) void
UCNV_FROM_U_CALLBACK_SUBSTITUTE(const void* context, UConverterFromUnicodeArgs* args,
                                const UChar* units, std::int32_t length,
                                UChar32 codePoint, int reason, UErrorCode* status)
{
  MO2R_SYSTEM(UCNV_FROM_U_CALLBACK_SUBSTITUTE)
  system(context, args, units, length, codePoint, reason, status);
}

__declspec(dllexport) void ucnv_cbToUWriteUChars(UConverterToUnicodeArgs* args,
                                                 const UChar* source, std::int32_t length,
                                                 std::int32_t offset, UErrorCode* status)
{
  MO2R_SYSTEM(ucnv_cbToUWriteUChars) return system(args, source, length, offset, status);
  fail(status, U_ILLEGAL_ARGUMENT_ERROR);
}

__declspec(dllexport) void ucnv_cbFromUWriteUChars(UConverterFromUnicodeArgs* args,
                                                   const UChar** source,
                                                   const UChar* sourceLimit,
                                                   std::int32_t offset, UErrorCode* status)
{
  MO2R_SYSTEM(ucnv_cbFromUWriteUChars)
  return system(args, source, sourceLimit, offset, status);
  fail(status, U_ILLEGAL_ARGUMENT_ERROR);
}

__declspec(dllexport) void ucnv_toUnicode(UConverter* converter, UChar** target,
                                          const UChar* targetLimit, const char** source,
                                          const char* sourceLimit, std::int32_t* offsets,
                                          UBool flush, UErrorCode* status)
{
  MO2R_SYSTEM(ucnv_toUnicode)
  return system(converter, target, targetLimit, source, sourceLimit, offsets, flush,
                status);
  fail(status, U_ILLEGAL_ARGUMENT_ERROR);
}

__declspec(dllexport) void ucnv_fromUnicode(UConverter* converter, char** target,
                                            const char* targetLimit,
                                            const UChar** source,
                                            const UChar* sourceLimit,
                                            std::int32_t* offsets, UBool flush,
                                            UErrorCode* status)
{
  MO2R_SYSTEM(ucnv_fromUnicode)
  return system(converter, target, targetLimit, source, sourceLimit, offsets, flush,
                status);
  fail(status, U_ILLEGAL_ARGUMENT_ERROR);
}

__declspec(dllexport) std::int32_t ucnv_toUCountPending(const UConverter* converter,
                                                        UErrorCode* status)
{
  MO2R_SYSTEM(ucnv_toUCountPending) return system(converter, status);
  fail(status, U_ILLEGAL_ARGUMENT_ERROR);
  return 0;
}

__declspec(dllexport) std::int32_t ucnv_fromUCountPending(const UConverter* converter,
                                                          UErrorCode* status)
{
  MO2R_SYSTEM(ucnv_fromUCountPending) return system(converter, status);
  fail(status, U_ILLEGAL_ARGUMENT_ERROR);
  return 0;
}

__declspec(dllexport) const char* ucnv_getStandardName(const char* name,
                                                       const char* standard,
                                                       UErrorCode* status)
{
  MO2R_SYSTEM(ucnv_getStandardName) return system(name, standard, status);
  fail(status, U_ILLEGAL_ARGUMENT_ERROR);
  return nullptr;
}

__declspec(dllexport) std::int32_t ucnv_countAvailable()
{
  MO2R_SYSTEM(ucnv_countAvailable) return system();
  return 0;
}

__declspec(dllexport) const char* ucnv_getAvailableName(std::int32_t index)
{
  MO2R_SYSTEM(ucnv_getAvailableName) return system(index);
  return nullptr;
}

}  // extern "C"
