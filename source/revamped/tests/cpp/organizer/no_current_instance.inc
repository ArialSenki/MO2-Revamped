// settings.cpp links the NXM registration path. This test has no current instance.
std::unique_ptr<Instance> InstanceManager::currentInstance() const
{
  return nullptr;
}

QString Instance::iniPath() const
{
  return {};
}

QString Instance::commandLineIdentifier() const
{
  return {};
}

bool Instance::isPortable() const
{
  return false;
}
