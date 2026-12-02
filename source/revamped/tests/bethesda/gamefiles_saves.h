// MO2 Revamped: tests of each game's saves in the Saves tab (not shipped), included by
// gamefiles_test.cpp after gamefiles_games.h: the files deleted or copied with a save,
// the details and card of every format, the plugins a save misses, and saves that are
// cut, damaged, held by another program or changed after they were listed. Every save
// here is made by the test, in its own folder.

// ---- whole saves

struct SaveSpec
{
  QByteArray name     = "Hero";
  QByteArray location = "Whiterun";
  std::uint32_t width  = 4;
  std::uint32_t height = 3;
  QList<QByteArray> plugins{"Active.esm", "Inactive.esp", "Missing.esp"};
  QList<QByteArray> light{"Light.esl"};
  QList<QByteArray> medium{"Medium.esm"};
  std::uint64_t fileTime = 133500000000000000ULL;
};

QByteArray pixelBytes(std::uint64_t n)
{
  QByteArray out(static_cast<qsizetype>(n), '\0');
  for (qsizetype i = 0; i < out.size(); ++i) {
    out[i] = static_cast<char>(i * 13);
  }
  return out;
}

QByteArray fallout3Save(bool newVegas, const SaveSpec& s)
{
  SaveBytes f;
  f.raw("FO3SAVEGAME").v(std::uint32_t{0x53}).v(std::uint32_t{0x30}).raw("|");
  if (newVegas) {
    f.raw("ENGLISH").zeros(57).raw("|");
  }
  f.v(s.width).raw("|").v(s.height).raw("|").v(std::uint32_t{3}).raw("|");
  f.f3(s.name).f3("Drifter").v(std::int32_t{5}).raw("|").f3(s.location).f3("000.12.03");
  f.raw(pixelBytes(std::uint64_t{s.width} * s.height * 3)).zeros(5);
  f.v(static_cast<std::uint8_t>(s.plugins.size())).raw("|");
  for (const QByteArray& p : s.plugins) {
    f.f3(p);
  }
  return f.b;
}

void creationLists(SaveBytes& f, const SaveSpec& s)
{
  f.v(static_cast<std::uint8_t>(s.plugins.size()));
  for (const QByteArray& p : s.plugins) {
    f.w(p);
  }
  f.v(static_cast<std::uint16_t>(s.light.size()));
  for (const QByteArray& p : s.light) {
    f.w(p);
  }
}

// an LZ4 block of literals only
QByteArray lz4Literals(const QByteArray& in)
{
  QByteArray out;
  const qsizetype n = in.size();
  out.append(static_cast<char>((n < 15 ? n : 15) << 4));
  if (n >= 15) {
    qsizetype rest = n - 15;
    for (; rest >= 255; rest -= 255) {
      out.append(static_cast<char>(255));
    }
    out.append(static_cast<char>(rest));
  }
  return out + in;
}

QByteArray zlibPacked(const QByteArray& in)
{
  uLongf size = compressBound(static_cast<uLong>(in.size()));
  QByteArray out(static_cast<qsizetype>(size), '\0');
  compress2(reinterpret_cast<Bytef*>(out.data()), &size,
            reinterpret_cast<const Bytef*>(in.constData()), static_cast<uLong>(in.size()), 1);
  out.resize(static_cast<qsizetype>(size));
  return out;
}

// compression: 0 none, 1 zlib, 2 LZ4; version 9 is Skyrim 2011 (RGB, no such field)
QByteArray skyrimSave(const SaveSpec& s, int compression = 0, std::uint32_t version = 12)
{
  SaveBytes h;
  h.v(version).v(std::uint32_t{42}).w(s.name).v(std::uint32_t{31}).w(s.location)
      .w("Morndas").w("NordRace").v(std::uint16_t{1}).v(1.5f).v(2.5f).v(s.fileTime)
      .v(s.width).v(s.height);
  if (version >= 12) {
    h.v(static_cast<std::uint16_t>(compression));
  }
  SaveBytes body;
  body.v(std::uint8_t{78}).v(std::uint32_t{0});
  creationLists(body, s);
  SaveBytes f;
  f.raw("TESV_SAVEGAME").v(static_cast<std::uint32_t>(h.b.size())).raw(h.b);
  f.raw(pixelBytes(std::uint64_t{s.width} * s.height * (version >= 12 ? 4 : 3)));
  if (compression == 0 || version < 12) {
    f.raw(body.b);
  } else {
    const QByteArray packed = compression == 1 ? zlibPacked(body.b) : lz4Literals(body.b);
    f.v(static_cast<std::uint32_t>(body.b.size()))
        .v(static_cast<std::uint32_t>(packed.size()))
        .raw(packed);
  }
  return f.b;
}

QByteArray fallout4Save(const SaveSpec& s)
{
  SaveBytes h;
  h.v(std::uint32_t{15}).v(std::uint32_t{7}).w(s.name).v(std::uint32_t{12}).w(s.location)
      .w("0d").w("HumanRace").v(std::uint16_t{1}).v(0.0f).v(200.0f).v(s.fileTime)
      .v(s.width).v(s.height);
  SaveBytes f;
  f.raw("FO4_SAVEGAME").v(static_cast<std::uint32_t>(h.b.size())).raw(h.b);
  f.raw(pixelBytes(std::uint64_t{s.width} * s.height * 4));
  f.v(std::uint8_t{68}).w("1.10.163.0").v(std::uint32_t{0});
  creationLists(f, s);
  return f.b;
}

QByteArray oblivionSave(const SaveSpec& s, int month = 3)
{
  const auto time = [month](SaveBytes& f) {
    for (const int part : {2006, month, 0, 20, 1, 5, 6, 7}) {
      f.v(static_cast<std::uint16_t>(part));
    }
  };
  SaveBytes f;
  f.raw("TES4SAVEGAME").v(std::uint8_t{0}).v(std::uint8_t{125});
  time(f);
  f.v(std::uint32_t{1}).v(std::uint32_t{300}).v(std::uint32_t{42}).bz(s.name);
  f.v(std::uint16_t{12}).bz(s.location).v(12.5f).v(std::uint32_t{9999});
  time(f);
  f.v(static_cast<std::uint32_t>(8 + s.width * s.height * 3)).v(s.width).v(s.height);
  f.raw(pixelBytes(std::uint64_t{s.width} * s.height * 3));
  f.v(static_cast<std::uint8_t>(s.plugins.size()));
  for (const QByteArray& p : s.plugins) {
    f.bz(p);
  }
  return f.b;
}

QByteArray starfieldSave(const SaveSpec& s)
{
  SaveBytes d;
  d.raw("SFS_SAVEGAME").v(std::uint32_t{200}).v(std::uint32_t{1}).v(std::uint8_t{122});
  d.v(std::uint32_t{77}).w(s.name).v(std::uint32_t{31}).w(s.location).w("12.34.56");
  d.w("HumanRace").v(std::uint16_t{1}).v(1.0f).v(2.0f).v(s.fileTime);
  d.zeros(12).v(std::uint8_t{109}).w("1.14.70.0").w("1.14.70.0").v(std::uint32_t{500});
  const auto list = [&d](const QList<QByteArray>& names) {
    for (const QByteArray& p : names) {
      d.w(p);
      if (!isStarfieldSaveCorePlugin(p.toStdString())) {
        d.w("A Creation").w("SFBGS00X").v(std::uint16_t{0}).v(std::uint8_t{1});
      }
    }
  };
  d.v(static_cast<std::uint8_t>(s.plugins.size()));
  list(s.plugins);
  d.v(static_cast<std::uint16_t>(s.light.size()));
  list(s.light);
  d.v(static_cast<std::uint32_t>(s.medium.size()));
  list(s.medium);
  SaveBytes f;
  f.raw("BCPS").v(std::uint32_t{1}).v(std::uint64_t{0}).v(std::uint64_t{0});
  f.v(std::uint64_t{48}).v(static_cast<std::uint64_t>(d.b.size())).zeros(8);
  // in 250 KiB chunks, each on a 16-byte boundary
  for (qsizetype at = 0; at < d.b.size(); at += 250 * 1024) {
    while (f.b.size() % 16 != 0) {
      f.zeros(1);
    }
    f.raw(zlibPacked(d.b.mid(at, 250 * 1024)));
  }
  return f.b;
}

QByteArray morrowindSave(const SaveSpec& s)
{
  const auto fixed = [](SaveBytes& f, const QByteArray& text, int n) {
    f.raw(text.left(n)).zeros(n - static_cast<int>(std::min<qsizetype>(text.size(), n)));
  };
  SaveBytes f;
  f.raw("TES3").zeros(12).raw("HEDR").v(std::uint32_t{300}).v(1.3f).v(std::uint32_t{32});
  f.zeros(32);
  fixed(f, "My little save", 256);
  f.v(std::uint32_t{1234});
  for (const QByteArray& p : s.plugins) {
    f.raw("MAST").v(static_cast<std::uint32_t>(p.size() + 1)).raw(p).zeros(1);
    f.raw("DATA").v(std::uint32_t{8}).v(std::uint64_t{123456});
  }
  f.raw("GMDT").v(std::uint32_t{124}).v(50.6f).v(100.0f).zeros(16);
  fixed(f, s.location, 64);
  f.v(3.6f);
  fixed(f, s.name, 32);
  f.zeros(28).raw("SCRS").v(std::uint32_t{65536}).raw(pixelBytes(65536));
  f.raw("NPC_").v(std::uint32_t{4 + 4 + 7 + 8 + 12}).zeros(8);
  f.raw("NAME").v(std::uint32_t{7}).raw("player").zeros(1);
  f.raw("NPDT").v(std::uint32_t{12}).v(std::uint16_t{17}).zeros(10);
  return f.b;
}

// ---- helpers

const BethesdaSaveGame* ours(const std::shared_ptr<const ISaveGame>& save)
{
  return dynamic_cast<const BethesdaSaveGame*>(save.get());
}

// the one save of a folder's file, null if it isn't listed
template <class T>
std::shared_ptr<const ISaveGame> onlySave(Setup<T>& s, const QString& folder)
{
  const auto saves = s.game.listSaves(QDir(folder));
  return saves.size() == 1 ? saves[0] : nullptr;
}

QString cardText(ISaveGameInfoWidget* widget)
{
  QStringList out;
  for (QLabel* label : widget->findChildren<QLabel*>()) {
    QString text = label->text();
    text.remove(QChar(0x200B));
    out.append(text);
  }
  return out.join('\n');
}

const char* const Unread    = "The plugin list of this save can't be read";
const char* const AllActive = "Every plugin this save uses is active.";

// ---- the files that go with a save (the Saves tab deletes and copies these)

template <class T>
void checkSaveFiles(const QString& root, const QString& ext, const QString& co,
                    bool extender, const QByteArray& bytes)
{
  Setup<T> s(root);
  const QString folder = root + "/saves";
  const QString save   = folder + "/Hero 1." + ext;
  const QString coSave = folder + "/Hero 1." + co;
  write(save, bytes);
  // neighbours that are none of this save's
  for (const QString& other : {folder + "/Hero 1." + ext + ".bak", folder + "/Hero 10." + co,
                               folder + "/Hero 1.txt", folder + "/Hero." + co}) {
    write(other, "other");
  }
  const auto listed = onlySave(s, folder);
  CHECK(ours(listed) != nullptr);
  if (ours(listed) == nullptr) {
    return;
  }
  CHECK_EQ(listed->allFiles().join('|'), save);
  CHECK(!ours(listed)->hasScriptExtenderFile());

  // a folder of the co-save's name is not the co-save: deleting the save would take it
  write(coSave + "/inside.txt", "the user's");
  CHECK_EQ(listed->allFiles().join('|'), save);
  CHECK(!ours(listed)->hasScriptExtenderFile());
  CHECK(QDir(coSave).removeRecursively());

  write(coSave, "co-save");
  CHECK(ours(listed)->hasScriptExtenderFile());
  // also without a script extender feature (Morrowind, Fallout 4 VR: their extenders write
  // co-saves too, MO2 registers no loader for them)
  CHECK_EQ(listed->allFiles().join('|'), extender ? save + "|" + coSave : save);
}

void testSaveFiles(const QString& root)
{
  const SaveSpec s;
  const QByteArray skyrim = skyrimSave(s);
  checkSaveFiles<EnderalGame>(root + "/1", "ess", "skse", true, skyrim);
  checkSaveFiles<EnderalSEGame>(root + "/2", "ess", "skse", true, skyrim);
  checkSaveFiles<Fallout3Game>(root + "/3", "fos", "fose", true, fallout3Save(false, s));
  checkSaveFiles<Fallout4Game>(root + "/4", "fos", "f4se", true, fallout4Save(s));
  checkSaveFiles<Fallout4VRGame>(root + "/5", "fos", "f4se", true, fallout4Save(s));
  checkSaveFiles<FalloutNVGame>(root + "/6", "fos", "nvse", true, fallout3Save(true, s));
  checkSaveFiles<MorrowindGame>(root + "/7", "ess", "mwse", true, morrowindSave(s));
  checkSaveFiles<NehrimGame>(root + "/8", "ess", "obse", true, oblivionSave(s));
  checkSaveFiles<OblivionGame>(root + "/9", "ess", "obse", true, oblivionSave(s));
  checkSaveFiles<SkyrimGame>(root + "/10", "ess", "skse", true, skyrimSave(s, 0, 9));
  checkSaveFiles<SkyrimSEGame>(root + "/11", "ess", "skse", true, skyrim);
  checkSaveFiles<SkyrimVRGame>(root + "/12", "ess", "skse", true, skyrim);
  checkSaveFiles<StarfieldGame>(root + "/13", "sfs", "sfse", true, starfieldSave(s));
  checkSaveFiles<TtwGame>(root + "/14", "fos", "nvse", true, fallout3Save(true, s));

  // a save of a game MO2 hasn't set up yet: the save alone
  Game game(Fallout, root + "/none");
  write(root + "/none/a.fos", "x");
  write(root + "/none/a.", "x");
  const BethesdaSaveGame bare(&game, root + "/none/a.fos", {}, {});
  CHECK_EQ(bare.allFiles().join('|'), root + "/none/a.fos");
  // and without a reader there are no details
  CHECK(!bare.detailsRead() && bare.plugins().isEmpty() && bare.screenshot().isNull());
  CHECK(bare.getCreationTime() == QFileInfo(root + "/none/a.fos").lastModified());
}

// ---- details and card of each format, whole, cut and held

// whole: the plugins and the screenshot; cut: the card says the list can't be read
// instead of "nothing missing"; changed or held after listing: the same
template <class T>
void checkCard(const QString& root, const QString& ext, const QByteArray& bytes,
               const QByteArray& cut, const QStringList& light, const QStringList& medium)
{
  Setup<T> s(root);
  s.organizer.plugins.add("Active.esm", IPluginList::STATE_ACTIVE);
  s.organizer.plugins.add("Inactive.esp", IPluginList::STATE_INACTIVE);
  const auto info = s.template feature<SaveGameInfo>();
  const std::unique_ptr<ISaveGameInfoWidget> widget(info->getSaveGameWidget(nullptr));

  const QString folder = root + "/whole";
  const QString file   = folder + "/a." + ext;
  write(file, bytes);
  const auto whole = onlySave(s, folder);
  CHECK(ours(whole) != nullptr);
  if (ours(whole) == nullptr) {
    return;
  }
  CHECK_EQ(whole->getSaveGroupIdentifier(), "Hero");
  CHECK_EQ(whole->getFilepath(), file);
  CHECK(ours(whole)->detailsRead());
  CHECK_EQ(ours(whole)->plugins().join('|'), "Active.esm|Inactive.esp|Missing.esp");
  CHECK_EQ(ours(whole)->lightPlugins().join('|'), light.join('|'));
  CHECK_EQ(ours(whole)->mediumPlugins().join('|'), medium.join('|'));
  widget->setSave(*whole);
  QString text = cardText(widget.get());
  CHECK(text.contains("Hero") && text.contains("Missing.esp") && !text.contains("Active.esm"));
  CHECK(!text.contains(Unread) && !text.contains(AllActive));
  CHECK(!text.contains("Has script extender data"));
  CHECK(text.contains("(ESL)") == (!light.isEmpty() && ours(whole)->lightEnabled()));
  CHECK(text.contains("(ESH)") == !medium.isEmpty());

  // cut: the header reads, the lists don't
  write(root + "/cut/a." + ext, cut);
  const auto half = onlySave(s, root + "/cut");
  CHECK(ours(half) != nullptr);
  if (ours(half) != nullptr) {
    CHECK(!ours(half)->detailsRead() && ours(half)->plugins().isEmpty());
    widget->setSave(*half);
    text = cardText(widget.get());
    CHECK(text.contains(Unread) && !text.contains(AllActive));
    CHECK(info->getMissingAssets(*half).isEmpty());
  }

  // damaged after it was listed (the game writing over it)
  write(root + "/changed/a." + ext, bytes);
  const auto changed = onlySave(s, root + "/changed");
  write(root + "/changed/a." + ext, "not a save any more");
  CHECK(ours(changed) != nullptr);
  if (ours(changed) != nullptr) {
    CHECK(!ours(changed)->detailsRead());
    widget->setSave(*changed);
    text = cardText(widget.get());
    CHECK(text.contains(Unread) && !text.contains(AllActive));
  }

  // held by another program: not listed; held after listing: no details
  {
    Held held(file);
    CHECK(s.game.listSaves(QDir(folder)).empty());
  }
  const auto again = onlySave(s, folder);
  CHECK(ours(again) != nullptr);
  if (ours(again) != nullptr) {
    Held held(file);
    CHECK(!ours(again)->detailsRead());
    widget->setSave(*again);
    CHECK(cardText(widget.get()).contains(Unread));
  }

  // nothing missing, and a co-save
  s.organizer.plugins.add("Missing.esp", IPluginList::STATE_ACTIVE);
  s.organizer.plugins.setState("Inactive.esp", IPluginList::STATE_ACTIVE);
  for (const QString& name : light + medium) {
    s.organizer.plugins.add(name, IPluginList::STATE_ACTIVE);
  }
  write(folder + "/a." + ours(whole)->coSavePath().section('.', -1), "co");
  widget->setSave(*whole);
  text = cardText(widget.get());
  CHECK(text.contains(AllActive) && text.contains("Has script extender data"));
  CHECK(info->getMissingAssets(*whole).isEmpty());

  // cut at many lengths and with bytes changed: never a crash or a hang
  std::uint32_t seed = 12345;
  const auto random  = [&seed](qsizetype below) {
    seed = seed * 1103515245u + 12345u;
    return static_cast<qsizetype>((seed >> 8) % static_cast<std::uint32_t>(below));
  };
  const qsizetype step = std::max<qsizetype>(1, bytes.size() / 150);
  for (int round = 0; round < 300; ++round) {
    QByteArray bad = bytes;
    if (round < 150) {
      bad.truncate(std::min(bytes.size(), round * step));
    } else {
      for (int i = 0; i <= round % 4; ++i) {
        bad[random(std::min<qsizetype>(bad.size(), 600))] = static_cast<char>(random(256));
      }
    }
    write(root + "/fuzz/a." + ext, bad);
    for (const auto& save : s.game.listSaves(QDir(root + "/fuzz"))) {
      widget->setSave(*save);
      info->getMissingAssets(*save);
    }
  }
  CHECK(true);
}

void testSaveCards(const QString& root)
{
  const SaveSpec s;
  const QStringList light{"Light.esl"};
  const QByteArray f3 = fallout3Save(false, s), nv = fallout3Save(true, s);
  checkCard<Fallout3Game>(root + "/f3", "fos", f3, f3.chopped(8), {}, {});
  checkCard<FalloutNVGame>(root + "/nv", "fos", nv, nv.chopped(8), {}, {});
  int n = 0;
  for (const int compression : {0, 1, 2}) {
    const QByteArray se = skyrimSave(s, compression);
    checkCard<SkyrimSEGame>(root + "/se" + QString::number(n++), "ess", se,
                            se.chopped(compression == 1 ? 20 : 8), light, {});
  }
  const QByteArray le = skyrimSave(s, 0, 9);
  checkCard<SkyrimGame>(root + "/le", "ess", le, le.chopped(8), light, {});
  const QByteArray f4 = fallout4Save(s);
  checkCard<Fallout4Game>(root + "/f4", "fos", f4, f4.chopped(8), light, {});
  const QByteArray ob = oblivionSave(s);
  checkCard<OblivionGame>(root + "/ob", "ess", ob, ob.chopped(8), {}, {});
  const QByteArray sf = starfieldSave(s);
  checkCard<StarfieldGame>(root + "/sf", "sfs", sf, sf.chopped(20), light, {"Medium.esm"});

  // the details' own sizes: strings and lists longer than what is read first
  const auto reads = [&root](auto tag, const QString& at, const QString& ext,
                             const QByteArray& bytes, qsizetype plugins, qsizetype lights) {
    using T = typename decltype(tag)::type;
    Setup<T> setup(root + "/" + at);
    write(root + "/" + at + "/saves/a." + ext, bytes);
    const auto save = onlySave(setup, root + "/" + at + "/saves");
    CHECK(ours(save) != nullptr);
    if (ours(save) != nullptr) {
      CHECK(ours(save)->detailsRead());
      CHECK(ours(save)->plugins().size() == plugins);
      CHECK(ours(save)->lightPlugins().size() == lights);
    }
  };
  SaveSpec big;
  big.name = QByteArray(6000, 'n');
  big.plugins.clear();
  for (int i = 0; i < 255; ++i) {
    big.plugins.append(QByteArray(600, 'p'));
  }
  reads(std::type_identity<Fallout3Game>{}, "bf3", "fos", fallout3Save(false, big), 255, 0);
  SaveSpec lists;
  lists.name = QByteArray(6000, 'n');
  lists.light.clear();
  for (int i = 0; i < 40; ++i) {
    lists.light.append(QByteArray(30000, 'l'));
  }
  for (const int compression : {0, 1, 2}) {
    reads(std::type_identity<SkyrimSEGame>{}, "bse" + QString::number(compression), "ess",
          skyrimSave(lists, compression), 3, 40);
  }
  reads(std::type_identity<Fallout4Game>{}, "bf4", "fos", fallout4Save(lists), 3, 40);
  reads(std::type_identity<StarfieldGame>{}, "bsf", "sfs", starfieldSave(lists), 3, 40);
  SaveSpec shot;
  shot.width  = 700;
  shot.height = 600;
  reads(std::type_identity<OblivionGame>{}, "bob", "ess", oblivionSave(shot), 3, 0);
  SaveSpec many;
  many.plugins.clear();
  for (int i = 0; i < 2000; ++i) {
    many.plugins.append("A long plugin name number " + QByteArray::number(i) + ".esp");
  }
  reads(std::type_identity<MorrowindGame>{}, "bmw", "ess", morrowindSave(many), 2000, 0);

  // the screenshot's shape comes from the file: a damaged width doesn't make a picture
  // of hundreds of thousands of rows
  SaveSpec tall;
  tall.width  = 1;
  tall.height = 600;
  const auto picture = [&root](auto tag, const QString& at, const QString& ext,
                               const QByteArray& bytes) {
    using T = typename decltype(tag)::type;
    Setup<T> setup(root + "/" + at);
    write(root + "/" + at + "/saves/a." + ext, bytes);
    const auto save = onlySave(setup, root + "/" + at + "/saves");
    CHECK(ours(save) != nullptr);
    if (ours(save) == nullptr) {
      return QImage();
    }
    CHECK(ours(save)->detailsRead());
    return ours(save)->screenshot();
  };
  CHECK(picture(std::type_identity<SkyrimSEGame>{}, "tse", "ess", skyrimSave(tall))
            .height() <= 4 * 320);
  CHECK(picture(std::type_identity<Fallout4Game>{}, "tf4", "fos", fallout4Save(tall))
            .height() <= 4 * 384);
  CHECK(picture(std::type_identity<FalloutNVGame>{}, "tnv", "fos", fallout3Save(true, tall))
            .height() <= 4 * 256);
  const SaveSpec usual;
  CHECK(picture(std::type_identity<SkyrimSEGame>{}, "use", "ess", skyrimSave(usual)).width() ==
        320);
  CHECK(picture(std::type_identity<OblivionGame>{}, "uob", "ess", oblivionSave(usual)).size() ==
        QSize(4, 3));
  SaveSpec none;
  none.width = none.height = 0;
  CHECK(picture(std::type_identity<Fallout4Game>{}, "nf4", "fos", fallout4Save(none)).isNull());
  CHECK(picture(std::type_identity<OblivionGame>{}, "nob", "ess", oblivionSave(none)).isNull());

  // a body Skyrim's reader can't place: a compression it doesn't know
  Setup<SkyrimSEGame> se(root + "/unknown");
  {
    QByteArray bytes = skyrimSave(usual, 1);
    // the compression field is right before the screenshot
    const qsizetype at = bytes.indexOf(pixelBytes(4 * 3 * 4)) - 2;
    bytes[at]          = 7;
    write(root + "/unknown/saves/a.ess", bytes);
    const auto save = onlySave(se, root + "/unknown/saves");
    CHECK(ours(save) != nullptr && !ours(save)->detailsRead());
  }

  // the game's own time; a time no game writes: the file's
  const auto when = [&root](auto tag, const QString& at, const QString& ext,
                            const QByteArray& bytes) {
    using T = typename decltype(tag)::type;
    Setup<T> setup(root + "/" + at);
    const QString file = root + "/" + at + "/saves/a." + ext;
    write(file, bytes);
    setTime(file, QDateTime(QDate(2001, 2, 3), QTime(4, 5, 6), QTimeZone::UTC));
    const auto save = onlySave(setup, root + "/" + at + "/saves");
    CHECK(save != nullptr);
    return save ? save->getCreationTime().toUTC().date().year() : 0;
  };
  CHECK(when(std::type_identity<SkyrimSEGame>{}, "w1", "ess", skyrimSave(usual)) == 2024);
  for (const std::uint64_t time : {std::uint64_t{0}, std::uint64_t{0xFFFFFFFFFFFFFFFFULL}}) {
    SaveSpec odd;
    odd.fileTime      = time;
    const QString tag = QString::number(time % 10);
    CHECK(when(std::type_identity<SkyrimSEGame>{}, "w2" + tag, "ess", skyrimSave(odd)) == 2001);
    CHECK(when(std::type_identity<Fallout4Game>{}, "w3" + tag, "fos", fallout4Save(odd)) ==
          2001);
    CHECK(when(std::type_identity<StarfieldGame>{}, "w4" + tag, "sfs", starfieldSave(odd)) ==
          2001);
  }
  CHECK(when(std::type_identity<OblivionGame>{}, "w5", "ess", oblivionSave(usual)) == 2006);
  CHECK(when(std::type_identity<OblivionGame>{}, "w6", "ess", oblivionSave(usual, 13)) == 2001);

  // a character or place with "%2" in it is shown as it is
  SaveSpec percent;
  percent.name     = "A%2B%3";
  percent.location = "C%1";
  Setup<SkyrimSEGame> p(root + "/percent");
  write(root + "/percent/saves/a.ess", skyrimSave(percent));
  const auto named = onlySave(p, root + "/percent/saves");
  CHECK(named != nullptr);
  if (named) {
    CHECK_EQ(named->getName(), "A%2B%3, #42, Level 31, C%1");
  }
  // no location: the card's line has the level alone
  SaveSpec nowhere;
  nowhere.location = "";
  write(root + "/percent/saves/a.ess", skyrimSave(nowhere));
  const auto lost = onlySave(p, root + "/percent/saves");
  const std::unique_ptr<ISaveGameInfoWidget> widget(
      p.feature<SaveGameInfo>()->getSaveGameWidget(nullptr));
  CHECK(lost != nullptr);
  if (lost) {
    widget->setSave(*lost);
    CHECK(cardText(widget.get()).contains("Level 31\n"));
  }
}

// ---- Morrowind's card and name

void testMorrowindCard(const QString& root)
{
  Setup<MorrowindGame> s(root);
  s.organizer.plugins.add("Active.esm", IPluginList::STATE_ACTIVE);
  const auto info = s.feature<SaveGameInfo>();
  const std::unique_ptr<ISaveGameInfoWidget> widget(info->getSaveGameWidget(nullptr));
  const SaveSpec spec;
  const QByteArray bytes = morrowindSave(spec);
  const QString folder   = root + "/saves";
  const QString file     = folder + "/Hero0001.ess";
  write(file, bytes);
  const auto save = onlySave(s, folder);
  const auto mw   = dynamic_cast<const MorrowindSaveGame*>(save.get());
  CHECK(mw != nullptr);
  if (mw == nullptr) {
    return;
  }
  CHECK(mw->playerLevel() == 17 && mw->detailsRead());
  CHECK(mw->screenshot().size() == QSize(252, 192));
  CHECK_EQ(mw->plugins().join('|'), "Active.esm|Inactive.esp|Missing.esp");
  widget->setSave(*save);
  QString text = cardText(widget.get());
  CHECK(text.contains("Level 17, Whiterun") && text.contains("Health 51 of 100"));
  CHECK(text.contains("My little save, day 4"));
  CHECK(text.contains("Inactive.esp") && text.contains("Missing.esp"));
  CHECK(!text.contains(Unread) && !text.contains(AllActive));

  // a character or place with "%2" in it is shown as it is
  SaveSpec percent;
  percent.name     = "A%2B";
  percent.location = "C%1";
  write(root + "/percent/saves/quick.ess", morrowindSave(percent));
  const auto named = onlySave(s, root + "/percent/saves");
  CHECK(named != nullptr);
  if (named) {
    CHECK_EQ(named->getName(), "A%2B, #0, C%1");
  }
  SaveSpec nowhere;
  nowhere.location = "";
  write(root + "/percent/saves/quick.ess", morrowindSave(nowhere));
  const auto lost = onlySave(s, root + "/percent/saves");
  CHECK(lost != nullptr);
  if (lost) {
    widget->setSave(*lost);
    CHECK(cardText(widget.get()).contains("Level 17\n"));
  }

  // cut after the header: the plugins are known, the level and picture aren't
  write(folder + "/Hero0001.ess", bytes.left(bytes.indexOf("SCRS") + 100));
  const auto half = onlySave(s, folder);
  const auto cut  = dynamic_cast<const MorrowindSaveGame*>(half.get());
  CHECK(cut != nullptr);
  if (cut != nullptr) {
    CHECK(cut->playerLevel() == 0 && cut->screenshot().isNull());
    CHECK(cut->detailsRead() && cut->plugins().size() == 3);
  }
  // the player's record cut off: the picture, no level
  write(file, bytes.left(bytes.indexOf("NPDT")));
  const auto noLevel = onlySave(s, folder);
  const auto flat    = dynamic_cast<const MorrowindSaveGame*>(noLevel.get());
  CHECK(flat != nullptr && flat->playerLevel() == 0 && !flat->screenshot().isNull());

  // damaged or held after it was listed: the card says so, not "nothing missing"
  for (int kind = 0; kind < 2; ++kind) {
    write(file, bytes);
    const auto listed = onlySave(s, folder);
    CHECK(listed != nullptr);
    if (listed == nullptr) {
      continue;
    }
    std::unique_ptr<Held> held;
    if (kind == 0) {
      write(file, "not a save any more");
    } else {
      held = std::make_unique<Held>(file);
    }
    widget->setSave(*listed);
    text = cardText(widget.get());
    CHECK(text.contains(Unread) && !text.contains(AllActive));
  }
  write(file, bytes);
  {
    Held held(file);
    CHECK(s.game.listSaves(QDir(folder)).empty());
  }

  std::uint32_t seed = 99;
  for (int round = 0; round < 200; ++round) {
    QByteArray bad = bytes;
    seed           = seed * 1103515245u + 12345u;
    if (round < 100) {
      bad.truncate(bytes.size() * round / 100);
    } else {
      bad[(seed >> 8) % 500] = static_cast<char>(seed);
      bad[bytes.size() - 1 - (seed >> 16) % 60] = static_cast<char>(seed >> 3);
    }
    write(root + "/fuzz/a.ess", bad);
    for (const auto& each : s.game.listSaves(QDir(root + "/fuzz"))) {
      widget->setSave(*each);
    }
  }
}

// ---- the plugins a save misses, and the mods that have them

void testMissingAssets(const QString& root)
{
  Setup<StarfieldGame> s(root);
  SaveSpec spec;
  spec.plugins = {"Active.esm", "Inactive.esp", "Missing.esp", "Data.esm"};
  spec.light   = {"Light.esl"};
  spec.medium  = {"Medium.esm"};
  write(root + "/saves/a.sfs", starfieldSave(spec));
  const auto save = onlySave(s, root + "/saves");
  CHECK(save != nullptr);
  if (save == nullptr) {
    return;
  }
  auto& plugins = s.organizer.plugins;
  plugins.add("Active.esm", IPluginList::STATE_ACTIVE);
  plugins.add("Inactive.esp", IPluginList::STATE_INACTIVE, "ModA");
  plugins.add("Data.esm", IPluginList::STATE_INACTIVE, "data");

  const QString data = s.game.dataDirectory().absolutePath();
  Mod a, b, fromData;
  a.title         = "ModA";
  a.folder        = root + "/mods/ModA";
  b.title         = "ModB";
  b.folder        = root + "/mods/ModB";
  fromData.title  = "data";
  fromData.folder = data;
  s.organizer.mods.mods = {{"ModA", &a}, {"ModB", &b}, {"data", &fromData}};
  s.organizer.mods.byPriority = {"ModA", "gone", "ModB", "ModB", "data"};
  s.organizer.overwrite = root + "/overwrite";
  write(a.folder + "/Inactive.esp", "x");
  write(a.folder + "/other.esp", "x");
  write(b.folder + "/MISSING.ESP", "x");
  write(b.folder + "/Medium.esm", "x");
  write(data + "/Data.esm", "x");
  write(data + "/Missing.esp", "x");
  write(s.organizer.overwrite + "/Light.esl", "x");
  write(s.organizer.overwrite + "/unrelated.esp", "x");

  const auto info    = s.feature<SaveGameInfo>();
  const auto missing = info->getMissingAssets(*save);
  CHECK_EQ(QStringList(missing.keys()).join('|'),
           "Data.esm|Inactive.esp|Light.esl|Medium.esm|Missing.esp");
  CHECK_EQ(missing.value("Inactive.esp").join('|'), "ModA");
  CHECK_EQ(missing.value("Missing.esp").join('|'), "ModB");
  CHECK_EQ(missing.value("Medium.esm").join('|'), "ModB");
  CHECK_EQ(missing.value("Data.esm").join('|'), "data");
  CHECK_EQ(missing.value("Light.esl").join('|'), "<overwrite>");
}

// ---- what the readers refuse

void testSaveReaders()
{
  const auto view = [](const QByteArray& a) {
    return std::as_bytes(std::span(a.constData(), static_cast<std::size_t>(a.size())));
  };
  const SaveSpec spec;
  // Fallout 3: a name padded with NULs, a screenshot of a damaged size
  SaveSpec padded;
  padded.name        = QByteArray("Hero\0\0\0", 7);
  const QByteArray p = fallout3Save(false, padded);
  const auto header  = readFallout3SaveInfo(view(p), Fallout3Layout::Fallout3);
  CHECK(header && header->playerName == "Hero");
  if (header) {
    Fallout3SaveInfo huge = *header;
    huge.screenshotWidth  = 100000;
    CHECK(!readFallout3SaveData(view(p), huge));
    CHECK(fallout3SaveDataBound(huge, 512) < 512u * 1024 * 1024);
  }
  // Fallout 4: no screenshot or one of a damaged size; a header too big
  Fallout4SaveInfo f4;
  CHECK(f4.screenshotBytes() == 0);
  f4.screenshotWidth  = 100000;
  f4.screenshotHeight = 1;
  CHECK(f4.screenshotBytes() == 0);
  QByteArray big = fallout4Save(spec);
  big.replace(12, 4, QByteArray(4, '\xFF'));
  CHECK(!readFallout4SaveInfo(view(big)));
  // Skyrim: how much of the file a body's start can take; a layout past the bytes
  SkyrimSaveInfo sky;
  SkyrimBodyLayout layout;
  layout.offset         = 100;
  layout.compressedSize = 1u << 30;
  sky.compression       = SkyrimCompression::Zlib;
  CHECK(skyrimSaveDataBound(sky, layout, 1000) == 100 + 1000 + 1 + 4096);
  sky.compression = SkyrimCompression::None;
  CHECK(skyrimSaveDataBound(sky, layout, 1000) == 1100);
  CHECK(!readSkyrimSaveData(view(QByteArray(50, '\0')), sky, layout, 1000));
  // Starfield: a container whose data starts inside its header
  QByteArray sf = starfieldSave(spec);
  sf.replace(24, 8, QByteArray(8, '\0'));
  CHECK(!readStarfieldContainer(view(sf)));
  // Morrowind: another character's record smaller than its own name
  QByteArray mw     = morrowindSave(spec);
  const qsizetype at = mw.indexOf("NPC_");
  SaveBytes other;
  other.raw("NPC_").v(std::uint32_t{2}).zeros(8).raw("NAME").v(std::uint32_t{6}).raw("guard")
      .zeros(1);
  mw.insert(at, other.b);
  const auto mwInfo = readMorrowindSaveInfo(view(mw));
  CHECK(mwInfo.has_value());
  if (mwInfo) {
    const auto data = readMorrowindSaveData(view(mw), *mwInfo);
    CHECK(data && !data->playerLevel);
  }
}

void testSaves(const QString& root)
{
  const auto run = [&root](const char* name, void (*test)(const QString&)) {
    std::printf("-- %s\n", name);
    std::fflush(stdout);
    test(root + "/" + name);
  };
  run("testSaveFiles", testSaveFiles);
  run("testSaveCards", testSaveCards);
  run("testMorrowindCard", testMorrowindCard);
  run("testMissingAssets", testMissingAssets);
  std::printf("-- testSaveReaders\n");
  testSaveReaders();
}
