// The profile and process tests model a global instance by its directory.
// settings.cpp also needs these accessors for NXM registration.
QString Instance::iniPath() const
{
  return QDir(m_dir).filePath("ModOrganizer.ini");
}

QString Instance::commandLineIdentifier() const
{
  return QDir(m_dir).dirName();
}

bool Instance::isPortable() const
{
  return m_portable;
}
