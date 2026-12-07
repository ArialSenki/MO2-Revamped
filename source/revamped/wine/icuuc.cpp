// icuuc.dll for Wine and Proton only.
//
// Qt 6.12's Qt6Core.dll imports ICU's converters from icuuc.dll, which Windows
// 10 1903 and later ship in System32 (a forwarder to icu.dll). Wine 10 has no
// ICU at all, so Wine refused to load Qt6Core and MO2 ended before its first
// line, without a log. This library gives Qt the converter functions it imports
// and has no converters: every ucnv_open fails as ICU fails for a name it does
// not know, and Qt keeps its own codecs (UTF-8, UTF-16, UTF-32, Latin-1 and the
// system code page). Only the encodings ICU alone knows (Shift-JIS by name, for
// instance) are missing under Wine.
//
// The release puts it in vcruntime-wine\, which nothing loads from on Windows;
// the setup copies that folder's DLLs beside ModOrganizer.exe and in dlls\ only
// under Wine. Written for MO2 Revamped, not taken from ICU.

#include <cstdint>

extern "C" {

struct UConverter;
struct UConverterToUnicodeArgs;
struct UConverterFromUnicodeArgs;
using UChar     = char16_t;
using UChar32   = std::int32_t;
using UBool     = std::int8_t;
using UErrorCode = int;

using UConverterToUCallback   = void (*)(const void*, UConverterToUnicodeArgs*,
                                         const char*, std::int32_t, int, UErrorCode*);
using UConverterFromUCallback = void (*)(const void*, UConverterFromUnicodeArgs*,
                                         const UChar*, std::int32_t, UChar32, int,
                                         UErrorCode*);

// ICU's answer when the data of a converter cannot be found
constexpr UErrorCode U_FILE_ACCESS_ERROR = 4;
// ICU's answer for an argument it cannot use (no converter here)
constexpr UErrorCode U_ILLEGAL_ARGUMENT_ERROR = 1;

namespace
{
// ICU leaves a call alone when an earlier one already failed
bool failing(UErrorCode* status)
{
  return status == nullptr || *status > 0;
}

void fail(UErrorCode* status, UErrorCode code)
{
  if (!failing(status)) {
    *status = code;
  }
}
}  // namespace

__declspec(dllexport) UConverter* ucnv_open(const char*, UErrorCode* status)
{
  fail(status, U_FILE_ACCESS_ERROR);
  return nullptr;
}

__declspec(dllexport) void ucnv_close(UConverter*) {}

__declspec(dllexport) void ucnv_reset(UConverter*) {}

__declspec(dllexport) std::int8_t ucnv_getMaxCharSize(const UConverter*)
{
  return 1;
}

__declspec(dllexport) const char* ucnv_getName(const UConverter*, UErrorCode* status)
{
  fail(status, U_ILLEGAL_ARGUMENT_ERROR);
  return nullptr;
}

__declspec(dllexport) void ucnv_getToUCallBack(const UConverter*,
                                               UConverterToUCallback* action,
                                               const void** context)
{
  if (action != nullptr) {
    *action = nullptr;
  }
  if (context != nullptr) {
    *context = nullptr;
  }
}

__declspec(dllexport) void ucnv_getFromUCallBack(const UConverter*,
                                                 UConverterFromUCallback* action,
                                                 const void** context)
{
  if (action != nullptr) {
    *action = nullptr;
  }
  if (context != nullptr) {
    *context = nullptr;
  }
}

__declspec(dllexport) void ucnv_setToUCallBack(UConverter*, UConverterToUCallback,
                                               const void*, UConverterToUCallback* old,
                                               const void** oldContext,
                                               UErrorCode* status)
{
  ucnv_getToUCallBack(nullptr, old, oldContext);
  fail(status, U_ILLEGAL_ARGUMENT_ERROR);
}

__declspec(dllexport) void ucnv_setFromUCallBack(UConverter*, UConverterFromUCallback,
                                                 const void*,
                                                 UConverterFromUCallback* old,
                                                 const void** oldContext,
                                                 UErrorCode* status)
{
  ucnv_getFromUCallBack(nullptr, old, oldContext);
  fail(status, U_ILLEGAL_ARGUMENT_ERROR);
}

// the substitute callbacks: Qt only passes their addresses to the setters above
__declspec(dllexport) void UCNV_TO_U_CALLBACK_SUBSTITUTE(const void*,
                                                         UConverterToUnicodeArgs*,
                                                         const char*, std::int32_t, int,
                                                         UErrorCode*)
{}

__declspec(dllexport) void UCNV_FROM_U_CALLBACK_SUBSTITUTE(const void*,
                                                           UConverterFromUnicodeArgs*,
                                                           const UChar*, std::int32_t,
                                                           UChar32, int, UErrorCode*)
{}

__declspec(dllexport) void ucnv_cbToUWriteUChars(UConverterToUnicodeArgs*, const UChar*,
                                                 std::int32_t, std::int32_t,
                                                 UErrorCode* status)
{
  fail(status, U_ILLEGAL_ARGUMENT_ERROR);
}

__declspec(dllexport) void ucnv_cbFromUWriteUChars(UConverterFromUnicodeArgs*,
                                                   const UChar**, const UChar*,
                                                   std::int32_t, UErrorCode* status)
{
  fail(status, U_ILLEGAL_ARGUMENT_ERROR);
}

__declspec(dllexport) void ucnv_toUnicode(UConverter*, UChar**, const UChar*,
                                          const char**, const char*, std::int32_t*,
                                          UBool, UErrorCode* status)
{
  fail(status, U_ILLEGAL_ARGUMENT_ERROR);
}

__declspec(dllexport) void ucnv_fromUnicode(UConverter*, char**, const char*,
                                            const UChar**, const UChar*, std::int32_t*,
                                            UBool, UErrorCode* status)
{
  fail(status, U_ILLEGAL_ARGUMENT_ERROR);
}

__declspec(dllexport) std::int32_t ucnv_toUCountPending(const UConverter*,
                                                        UErrorCode* status)
{
  fail(status, U_ILLEGAL_ARGUMENT_ERROR);
  return 0;
}

__declspec(dllexport) std::int32_t ucnv_fromUCountPending(const UConverter*,
                                                          UErrorCode* status)
{
  fail(status, U_ILLEGAL_ARGUMENT_ERROR);
  return 0;
}

__declspec(dllexport) const char* ucnv_getStandardName(const char*, const char*,
                                                       UErrorCode* status)
{
  fail(status, U_ILLEGAL_ARGUMENT_ERROR);
  return nullptr;
}

__declspec(dllexport) std::int32_t ucnv_countAvailable()
{
  return 0;
}

__declspec(dllexport) const char* ucnv_getAvailableName(std::int32_t)
{
  return nullptr;
}

}  // extern "C"
