// Standalone Qt Core/Gui checks. Only the files made in the private temporary
// directory below are used for I/O. Other path forms are tested as strings.
#include "../../../upstream/modorganizer_super/installer_omod/src/omodimages.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QImageReader>
#include <QTemporaryDir>

#include <cstdio>

namespace
{
bool writeFixture(const QString& path, const QByteArray& data)
{
  QFile file(path);
  return file.open(QIODevice::WriteOnly | QIODevice::NewOnly) &&
         file.write(data) == data.size() && file.flush();
}

bool matches(const QImage& image, const QImage& original)
{
  if (image.isNull() || image.size() != original.size())
    return false;
  for (int y = 0; y < image.height(); ++y)
    for (int x = 0; x < image.width(); ++x)
      if (image.pixel(x, y) != original.pixel(x, y))
        return false;
  return true;
}
}

int main(int argc, char** argv)
{
  QCoreApplication app(argc, argv);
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
  using OmodImages::read;
  using OmodImages::resolve;
  // Require the Qt SVG plugin so an unsupported-format result cannot be
  // explained by a missing decoder in the test runtime.
  const auto formats = QImageReader::supportedImageFormats();
  CHECK(formats.contains("png"));
  CHECK(formats.contains("svg"));
  QTemporaryDir temp(QDir::temp().filePath(QStringLiteral("om-XXXXXX")));
  if (!temp.isValid())
    return 2;
  const QString root = temp.filePath(QStringLiteral("images"));
  const QString sibling = temp.filePath(QStringLiteral("images-extra"));
  const QString sub = QStringLiteral("art/\u00e9t\u00e9 \u5c71");
  if (!QDir().mkpath(root + "/" + sub) || !QDir().mkpath(sibling))
    return 2;

  QImage original(5, 3, QImage::Format_RGB32);
  original.fill(qRgb(30, 70, 90));
  original.setPixel(4, 2, qRgb(200, 125, 10));
  QByteArray png;
  QBuffer buffer(&png);
  if (!buffer.open(QIODevice::WriteOnly) || !original.save(&buffer, "PNG"))
    return 2;
  buffer.close();

  const QString relative = sub + "/card.png";
  const QString absolute = root + "/" + relative;
  const QString outside = sibling + "/card.png";
  CHECK(OmodImages::dataRoot(temp.path(), QDir::toNativeSeparators(root)) == root);
  CHECK(OmodImages::dataRoot(temp.path(), QString()).isEmpty());
  CHECK(OmodImages::dataRoot(QString(), root).isEmpty());
  CHECK(OmodImages::dataRoot(temp.path(), "images").isEmpty());
  CHECK(OmodImages::dataRoot(root, sibling).isEmpty());
  CHECK(OmodImages::dataRoot(root, root).isEmpty());
  CHECK(writeFixture(absolute, png));
  CHECK(writeFixture(outside, png));
  CHECK(resolve(root, relative) == absolute);
  CHECK(resolve(root + "/", "./" + relative) == absolute);
  CHECK(resolve(root, QDir::toNativeSeparators(relative)) == absolute);
  CHECK(resolve(root, absolute) == absolute);
  CHECK(resolve(root, QDir::toNativeSeparators(absolute)) == absolute);
  CHECK(matches(read(root, relative), original));
  CHECK(matches(read(root + "/", "./" + relative), original));
  CHECK(matches(read(root, absolute), original));
  CHECK(matches(read(root, QDir::toNativeSeparators(absolute)), original));
  CHECK(resolve(root, outside).isEmpty());
  CHECK(read(root, outside).isNull());
  CHECK(read(root, "missing.png").isNull());

  // The format comes from the bytes, independently of the name in the mod.
  CHECK(writeFixture(root + "/picture.jpg", png));
  CHECK(writeFixture(root + "/picture.txt", png));
  CHECK(matches(read(root, "picture.jpg"), original));
  CHECK(matches(read(root, "picture.txt"), original));
  CHECK(writeFixture(root + "/text.png", "Plain text"));
  CHECK(read(root, "text.png").isNull());
  const QByteArray svg = "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"5\" height=\"3\">"
                         "<rect width=\"5\" height=\"3\" fill=\"blue\"/></svg>";
  CHECK(writeFixture(root + "/vector.svg", svg));
  CHECK(read(root, "vector.svg").isNull());
  CHECK(writeFixture(root + "/vector.png", svg));
  CHECK(read(root, "vector.png").isNull());

  // Pure lexical checks. None of these names are passed to an I/O API.
  CHECK(resolve(root, QString()).isEmpty());
  CHECK(resolve(root, "../images-extra/card.png").isEmpty());
  CHECK(resolve(root, "art/../card.png").isEmpty());
  CHECK(resolve(root, "https://example.invalid/art/card.png").isEmpty());
  CHECK(resolve(root, "//example.invalid/art/card.png").isEmpty());
  CHECK(resolve(root, R"(\\example.invalid\art\card.png)").isEmpty());
  CHECK(resolve(root, "qrc:/art/card.png").isEmpty());
  std::printf("omod_images_test: %d passed, %d failed\n", passed, failed);
  return failed ? 1 : 0;
}
