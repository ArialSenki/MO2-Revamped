// Standalone QtCore checks. Only tiny in-memory buffers are used.
#include "../../../upstream/modorganizer_super/installer_omod/src/shaderpackage.h"

#include <QBuffer>
#include <QtEndian>
#include <cstdio>

namespace
{
using Package = OMOD::ShaderPackage;

QByteArray number(quint32 value)
{
  const auto little = qToLittleEndian(value);
  return QByteArray(reinterpret_cast<const char*>(&little), sizeof(little));
}

QByteArray package(quint32 count, const QByteArray& payload)
{
  return number(100) + number(count) + number(quint32(payload.size())) + payload;
}

QByteArray entry(const QByteArray& name, const QByteArray& code)
{
  return name + number(quint32(code.size())) + code;
}

bool read(Package& package, const QByteArray& bytes)
{
  QBuffer input;
  input.setData(bytes);
  return input.open(QIODevice::ReadOnly) && package.read(input);
}

QByteArray encoded(const Package& package)
{
  QBuffer output;
  if (!output.open(QIODevice::WriteOnly) || !package.write(output))
    return {};
  return output.data();
}

bool replace(Package& package, const QByteArray& name, const QByteArray& bytes)
{
  QBuffer input;
  input.setData(bytes);
  return input.open(QIODevice::ReadOnly) && package.replace(name, input);
}
}

int main()
{
  int passed = 0, failed = 0;
  const auto check = [&](bool ok, int line) {
    if (ok)
      ++passed;
    else {
      std::fprintf(stderr, "Failed at line %d\n", line);
      ++failed;
    }
  };
#define CHECK(expr) check((expr), __LINE__)
  constexpr auto limit = Package::MaxPackageBytes;
  constexpr auto shader = Package::MaxShaderBytes;
  constexpr auto count = Package::MaxShaders;
  CHECK(Package::validHeader(count, count * Package::EntryBytes));
  CHECK(!Package::validHeader(count + 1, limit));
  CHECK(!Package::validHeader(1, limit + 1));
  CHECK(!Package::validHeader(1, Package::EntryBytes - 1));
  CHECK(!Package::validHeader(0, 1));
  CHECK(Package::fitsPayload(limit - shader, shader));
  CHECK(!Package::fitsPayload(limit - shader + 1, shader));
  CHECK(!Package::fitsPayload(limit + 1, 0));
  CHECK(!Package::fitsPayload(0, shader + 1));

  const auto a = QByteArray("A.vso").leftJustified(Package::NameBytes, '\0');
  const auto b = QByteArray("B.pso").leftJustified(Package::NameBytes, '\0');
  const QByteArray code("a\0b", 3);
  const auto one = package(1, entry(a, code));
  const auto two = package(2, entry(a, code) + entry(b, "ok"));
  Package parsed;
  QBuffer closed;
  CHECK(!parsed.read(closed));
  CHECK(!parsed.write(closed));
  CHECK(!parsed.replace(a, closed));
  CHECK(read(parsed, package(0, {})));
  CHECK(encoded(parsed) == package(0, {}));
  CHECK(read(parsed, one));
  CHECK(encoded(parsed) == one);
  CHECK(read(parsed, two));
  CHECK(encoded(parsed) == two);

  // An incomplete second entry cannot replace the last complete package.
  CHECK(!read(parsed, two.left(10)));
  CHECK(!read(parsed, number(99) + two.mid(4)));
  CHECK(!read(parsed, two.chopped(1)));
  CHECK(!read(parsed, two + "x"));
  CHECK(!read(parsed, package(2, entry(a, "ok") + b + number(3) + "ab")));
  CHECK(!read(parsed, package(2, a + number(1) + entry(b, {}))));
  CHECK(!read(parsed, package(1, entry(a, code) + "x")));
  CHECK(encoded(parsed) == two);

  // Last replacement wins and the new byte count includes each header once.
  CHECK(read(parsed, package(2, entry(a, "old") + entry(a, code))));
  CHECK(encoded(parsed) == one);
  CHECK(!replace(parsed, "short", code));
  CHECK(encoded(parsed) == one);
  CHECK(replace(parsed, b, "ok"));
  CHECK(encoded(parsed) == two);
  CHECK(replace(parsed, a, "z"));
  CHECK(encoded(parsed) == package(2, entry(a, "z") + entry(b, "ok")));
  CHECK(read(parsed, encoded(parsed)));
  std::printf("omod_shader_bounds_test: %d passed, %d failed\n", passed, failed);
  return failed ? 1 : 0;
}
