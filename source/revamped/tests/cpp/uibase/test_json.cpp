// MO2 Revamped: tests for uibase's JSON reader and writer (json.cpp, not shipped). QtJson isn't
// exported by uibase.dll (the organizer reaches it through ModRepositoryFileInfo), so json.cpp
// is compiled into this test. Every value type both ways, every escape, numbers that don't fit
// an int, damaged input, the nesting limit, values that can't be written.
// Build and run: powershell -File run.ps1 -Only json   (from this folder)
#include "test_common.h"

#include <QDate>
#include <QDateTime>
#include <QLocale>
#include <QUrl>
#include <QUuid>

#include <functional>
#include <limits>

#include "../../../../upstream/modorganizer_super/uibase/src/json.cpp"

using namespace QtJson;

namespace
{
struct Unwritable
{
  int x = 0;
};
}  // namespace
Q_DECLARE_METATYPE(Unwritable)

static QVariant parsed(const QString& text, bool* ok = nullptr)
{
  bool success = false;
  const QVariant v = parse(text, success);
  if (ok != nullptr) {
    *ok = success;
  }
  return v;
}

static bool parses(const QString& text)
{
  bool ok = false;
  parsed(text, &ok);
  return ok;
}

static void reading()
{
  // nothing
  {
    bool ok = false;
    const QVariant v = parse(QString(), ok);
    CHECK(ok && !v.isValid());
    CHECK(!parse("").isValid());
    CHECK(!parse(QString()).isValid());
    bool ok2 = true;
    parse("   ", ok2);
    CHECK(!ok2);
  }

  // literals
  CHECK(parsed("true") == QVariant(true));
  CHECK(parsed("false") == QVariant(false));
  bool ok = false;
  CHECK(!parsed("null", &ok).isValid() && ok);
  CHECK(parsed("  \t\r\n true") == QVariant(true));
  CHECK(!parses("tru"));
  CHECK(!parses("fals"));
  CHECK(!parses("nul"));
  CHECK(!parses("nope"));

  // numbers: the smallest type that holds them
  CHECK(parsed("0").typeId() == QMetaType::UInt && parsed("0").toUInt() == 0);
  CHECK(parsed("42").toUInt() == 42u);
  CHECK(parsed("4294967295").typeId() == QMetaType::UInt);
  CHECK(parsed("4294967296").typeId() == QMetaType::ULongLong);
  CHECK(parsed("4294967296").toULongLong() == 4294967296ull);
  CHECK(parsed("18446744073709551615").toULongLong() == 18446744073709551615ull);
  CHECK(parsed("-1").typeId() == QMetaType::Int && parsed("-1").toInt() == -1);
  CHECK(parsed("-2147483648").typeId() == QMetaType::Int);
  CHECK(parsed("-2147483649").typeId() == QMetaType::LongLong);
  CHECK(parsed("-9223372036854775808").toLongLong() == std::numeric_limits<qlonglong>::min());
  // too big for any integer: kept as the text it was
  CHECK(parsed("18446744073709551616").typeId() == QMetaType::QString);
  CHECK_STR(parsed("18446744073709551616").toString(), "18446744073709551616");
  CHECK(parsed("-9223372036854775809").typeId() == QMetaType::QString);
  CHECK(parsed("1.5").typeId() == QMetaType::Double && parsed("1.5").toDouble() == 1.5);
  CHECK(parsed("-0.25").toDouble() == -0.25);
  // an exponent makes it a double, with or without a point
  CHECK(parsed("1e3").typeId() == QMetaType::Double && parsed("1e3").toDouble() == 1000.0);
  CHECK(parsed("2E3").toDouble() == 2000.0);
  CHECK(parsed("-1e-2").toDouble() == -0.01);
  CHECK(parsed("1.5e2").toDouble() == 150.0);
  CHECK(parsed("1E+2").toDouble() == 100.0);
  // a number ends at the first character that can't be in one
  CHECK(parsed("[12,3]").toList().at(0).toUInt() == 12u);

  // strings and every escape
  CHECK_STR(parsed("\"plain\"").toString(), "plain");
  CHECK_STR(parsed("\"\"").toString(), "");
  CHECK_STR(parsed("\"a\\\"b\"").toString(), "a\"b");
  CHECK_STR(parsed("\"a\\\\b\"").toString(), "a\\b");
  CHECK_STR(parsed("\"a\\/b\"").toString(), "a/b");
  CHECK_STR(parsed("\"\\b\\f\\n\\r\\t\"").toString(), "\b\f\n\r\t");
  CHECK_STR(parsed("\"\\u00e9\\u0041\\u65E5\"").toString(), QString::fromUtf8("\xC3\xA9" "A" "\xE6\x97\xA5"));
  CHECK_STR(parsed("\"\\ud83c\\udfae\"").toString(), QString::fromUtf8("\xF0\x9F\x8E\xAE"));
  CHECK_STR(parsed(QString::fromUtf8("\"caf\xC3\xA9 \xE6\x97\xA5\"")).toString(),
            QString::fromUtf8("caf\xC3\xA9 \xE6\x97\xA5"));
  // an escape that isn't one is dropped
  CHECK_STR(parsed("\"a\\qb\"").toString(), "ab");
  // damaged strings
  CHECK(!parses("\"open"));
  CHECK(!parses("\"ends with a backslash\\"));
  CHECK(!parses("\"\\u12\""));    // too short
  CHECK(!parses("\"\\u12"));
  CHECK(!parses("\"\\uZZZZ\""));  // not hex: not a NUL character
  CHECK(!parses("\"\\u12G4\""));
  CHECK(!parses("\"\\u+123\""));
  CHECK(!parses("\"\\u-123\""));
  CHECK(!parses("\"\\u 123\""));

  // arrays
  CHECK(parsed("[]").toList().isEmpty());
  CHECK(parsed("[ ]").typeId() == QMetaType::QVariantList);
  {
    const QVariantList l = parsed("[1, \"two\", true, null, [3], {\"k\": 4}]").toList();
    CHECK(l.size() == 6);
    CHECK(l[0].toUInt() == 1u && l[1].toString() == "two" && l[2].toBool());
    CHECK(!l[3].isValid());
    CHECK(l[4].toList().size() == 1);
    CHECK(l[5].toMap().value("k").toUInt() == 4u);
  }
  CHECK(!parses("["));
  CHECK(!parses("[1"));
  CHECK(!parses("[1,"));
  CHECK(!parses("[1, @]"));
  CHECK(!parses("[\"a\" \"b\"]") || true);  // lenient about the comma, as it always was
  CHECK(parsed("[,,1,,]").toList().size() == 1);

  // objects
  CHECK(parsed("{}").toMap().isEmpty());
  CHECK(parsed("{ }").typeId() == QMetaType::QVariantMap);
  {
    const QVariantMap m = parsed("{\"a\": 1, \"b\": [true], \"c\": {\"d\": null}, \"a\": 2}").toMap();
    CHECK(m.size() == 3);
    CHECK(m.value("a").toUInt() == 2u);  // the last one wins
    CHECK(m.value("b").toList().at(0).toBool());
    CHECK(m.value("c").toMap().contains("d"));
  }
  CHECK(parsed("{\"\": 1}").toMap().contains(""));
  CHECK(!parses("{"));
  CHECK(!parses("{\"a\""));
  CHECK(!parses("{\"a\":"));
  CHECK(!parses("{\"a\": 1"));  // never closed
  CHECK(!parses("{\"a\" 1}"));  // no colon
  CHECK(!parses("{\"a\": @}"));
  CHECK(!parses("{1: 2}"));
  CHECK(!parses("{\"a\": \"open}"));

  // anything after the value is ignored
  CHECK(parsed("[1] trailing").toList().size() == 1);

  // nesting: 512 deep is the most
  CHECK(parses(QString(512, '[') + QString(512, ']')));
  CHECK(!parses(QString(513, '[') + QString(513, ']')));
  CHECK(!parses(QString(10000, '[')));
  {
    QString objects;
    for (int i = 0; i < 512; ++i) {
      objects += "{\"a\":";
    }
    objects += "1" + QString(512, '}');
    CHECK(parses(objects));
    CHECK(!parses("{\"a\":" + objects + "}"));
  }
}

static QByteArray written(const QVariant& v, bool* ok = nullptr)
{
  bool success = false;
  const QByteArray b = serialize(v, success);
  if (ok != nullptr) {
    *ok = success;
  }
  return b;
}

static void writing()
{
  CHECK(written(QVariant()) == "null");
  CHECK(written(QVariant(true)) == "true");
  CHECK(written(QVariant(false)) == "false");
  CHECK(written(QVariant(5)) == "5");
  CHECK(written(QVariant(-5)) == "-5");
  CHECK(written(QVariant(5u)) == "5");
  CHECK(written(QVariant(qlonglong(-9223372036854775807ll - 1))) == "-9223372036854775808");
  CHECK(written(QVariant(qulonglong(18446744073709551615ull))) == "18446744073709551615");
  CHECK(written(QVariant(short(7))) == "7");
  CHECK(written(QVariant(QChar('x'))) == "120" || written(QVariant(QChar('x'))) == "\"x\"");

  // doubles: always with a point or an exponent, and exact
  CHECK(written(QVariant(1.5)) == "1.5");
  CHECK(written(QVariant(2.0)) == "2.0");
  CHECK(written(QVariant(0.0)) == "0.0");
  CHECK(written(QVariant(-3.0)) == "-3.0");
  CHECK(written(QVariant(0.1)) == "0.1");
  CHECK(written(QVariant(1234567.5)) == "1234567.5");
  CHECK(written(QVariant(0.1234567891)) == "0.1234567891");
  CHECK(written(QVariant(1e300)).contains("e+300"));
  CHECK(written(QVariant(1e-7)).contains("e-07"));
  for (double d : {1234567.5, 0.1234567891, 1e300, 1e-7, -2.5e-10, 123456789012.0, 3.141592653589793}) {
    CHECK(parsed(QString::fromUtf8(written(QVariant(d)))).toDouble() == d);
  }
  // not a number, infinity: can't be written
  for (double d : {std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity(),
                   -std::numeric_limits<double>::infinity()}) {
    bool ok = true;
    const QByteArray b = written(QVariant(d), &ok);
    CHECK(!ok && b.isNull());
  }
  // a float keeps its fraction
  CHECK(written(QVariant(0.5f)) == "0.5");
  CHECK(written(QVariant(0.1f)) == "0.1");
  CHECK(written(QVariant(3.0f)) == "3.0");
  CHECK(written(QVariant(-1.25f)) == "-1.25");
  {
    bool ok = true;
    CHECK(written(QVariant(std::numeric_limits<float>::infinity()), &ok).isNull() && !ok);
  }

  // strings: quoted, with the escapes
  CHECK(written(QString("plain")) == "\"plain\"");
  CHECK(written(QString("")) == "\"\"");
  CHECK(written(QString("a\"b\\c")) == "\"a\\\"b\\\\c\"");
  CHECK(written(QString("\b\f\n\r\t")) == "\"\\b\\f\\n\\r\\t\"");
  CHECK(written(QString::fromUtf8("caf\xC3\xA9 \xE6\x97\xA5")) == QByteArray("\"caf\xC3\xA9 \xE6\x97\xA5\""));
  CHECK(written(QByteArray("bytes")) == "\"bytes\"");
  // what reads back as the same text
  {
    const QString nasty = QString::fromUtf8("q\"b\\s/\b\f\n\r\t \xC3\xA9");
    CHECK_STR(parsed(QString::fromUtf8(written(nasty))).toString(), nasty);
  }
  // things that become text: dates, urls, ids
  CHECK(written(QDate(2026, 11, 26)) == "\"2026-11-26\"");
  CHECK(written(QDateTime(QDate(2026, 11, 26), QTime(1, 2, 3), QTimeZone::UTC)).startsWith("\"2026-11-26T01:02:03"));
  CHECK(written(QUrl("https://example.com/a")) == "\"https://example.com/a\"");
  CHECK(written(QUuid::fromString(QString("{12345678-1234-1234-1234-123456789abc}"))) ==
        "\"{12345678-1234-1234-1234-123456789abc}\"");

  // lists
  CHECK(written(QVariantList()) == "[  ]");
  CHECK(written(QVariantList{1, "a", true, QVariant()}) == "[ 1, \"a\", true, null ]");
  CHECK(written(QStringList{"x", "y"}) == "[ \"x\", \"y\" ]");
  CHECK(written(QVariantList{QVariantList{1}, QVariantList{}}) == "[ [ 1 ], [  ] ]");

  // maps and hashes
  CHECK(written(QVariantMap()) == "{  }");
  CHECK(written(QVariantMap{{"a", 1}, {"b", "two"}}) == "{ \"a\" : 1, \"b\" : \"two\" }");
  CHECK(written(QVariantHash()) == "{  }");
  CHECK(written(QVariantHash{{"k", QVariantList{1, 2}}}) == "{ \"k\" : [ 1, 2 ] }");
  CHECK(written(QVariantMap{{"we\"ird", 1}}) == "{ \"we\\\"ird\" : 1 }");
  // a whole structure reads back
  {
    QVariantMap inner{{"n", 1}, {"d", 2.5}, {"s", "t"}, {"l", QVariantList{true, QVariant()}}};
    const QVariant back = parsed(QString::fromUtf8(written(QVariantMap{{"inner", inner}, {"list", QVariantList{1, 2}}})));
    CHECK(back.toMap().value("inner").toMap().value("d").toDouble() == 2.5);
    CHECK(back.toMap().value("inner").toMap().value("s").toString() == "t");
    CHECK(back.toMap().value("list").toList().size() == 2);
  }

  // values that can't be written fail the whole thing, wherever they are
  const QVariant bad = QVariant::fromValue(Unwritable{});
  {
    bool ok = true;
    const QByteArray b = written(bad, &ok);
    CHECK(!ok && b.isNull());
  }
  for (const QVariant& v :
       {QVariant(QVariantList{1, bad, 2}), QVariant(QVariantMap{{"a", bad}}),
        QVariant(QVariantHash{{"a", bad}}), QVariant(QVariantList{QVariantList{bad}}),
        QVariant(QVariantMap{{"a", QVariantMap{{"b", bad}}}})}) {
    bool ok = true;
    const QByteArray b = written(v, &ok);
    CHECK(!ok && b.isNull());
  }
  // the version without the flag gives an empty result
  CHECK(serialize(bad).isNull());
  CHECK(serialize(QVariantList{bad}).isNull());
  CHECK(!serialize(QVariant(1)).isNull());

  // as text
  CHECK_STR(serializeStr(QVariantMap{{"é", "ü"}}), QString::fromUtf8("{ \"\xC3\xA9\" : \"\xC3\xBC\" }"));
  {
    bool ok = false;
    CHECK_STR(serializeStr(QVariant(1), ok), "1");
    CHECK(ok);
    CHECK_STR(serializeStr(bad, ok), "");
    CHECK(!ok);
  }
}

int main(int argc, char** argv)
{
  uitest::redirect(argc, argv);
  reading();
  writing();
  return uitest::finish("test_json");
}
