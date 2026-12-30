// clang-format off

#ifndef CSHARP_UTILS_H
#define CSHARP_UTILS_H

#include <type_traits>
#include <string>

#include <QFile>
#include "fomodlimits.h"

#include <msclr\marshal_cppstd.h>

#using <System.dll>

namespace CSharp {

  /**
   * Handy functions.
   */
  inline std::string to_string(System::String^ value) {
    return msclr::interop::marshal_as<std::string>(value);
  }
  inline std::wstring to_wstring(System::String^ value) {
    return msclr::interop::marshal_as<std::wstring>(value);
  }
  inline QString to_qstring(System::String^ value) {
    msclr::interop::marshal_context ctx;
    return QString::fromWCharArray(ctx.marshal_as<const wchar_t*>(value));
  }

  template <class Str>
  inline System::String^ from_string(Str const& string) {
    return msclr::interop::marshal_as<System::String^>(string);
  }
  inline System::String^ from_string(QString const& string) {
    return msclr::interop::marshal_as<System::String^>(string.toStdWString().c_str());
  }

  // The requested name can differ from the temporary filename, e.g. after a
  // script maps an entry to a new name. Respect the stricter of the two.
  inline cli::array<System::Byte>^ readInput(const QString& path, quint64 limit) {
    const auto actual = FomodLimits::limitFor(path);
    if (actual && (!limit || actual < limit)) {
      limit = actual;
    }
    if (!limit) {
      // Ordinary game data requested by an authorized script keeps its API.
      return System::IO::File::ReadAllBytes(from_string(path));
    }

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
      throw gcnew System::IO::IOException("Could not open the FOMOD input.");
    }
    auto data = FomodLimits::readBounded(file, limit);
    if (!data) {
      throw gcnew System::IO::IOException("Could not read the FOMOD input within its size limit.");
    }
    auto bytes = gcnew cli::array<System::Byte>(static_cast<int>(data->size()));
    if (bytes->Length) {
      System::Runtime::InteropServices::Marshal::Copy(
          System::IntPtr(data->data()), bytes, 0, bytes->Length);
    }
    return bytes;
  }

}

#endif
