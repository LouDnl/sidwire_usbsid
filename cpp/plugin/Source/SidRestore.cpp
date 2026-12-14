#include "SidRestore.h"

namespace sidrestore {

juce::File& fileOverride()
{
    static juce::File f;
    return f;
}

juce::File file()
{
    return fileOverride() != juce::File() ? fileOverride() : migration::filesDir().getChildFile ("SIDwire.c64u-restore");
}

namespace {

std::unique_ptr<juce::XmlElement> read()
{
    auto xml = juce::XmlDocument::parse (file());
    if (xml == nullptr || ! xml->hasTagName ("SidRestore"))
        xml = std::make_unique<juce::XmlElement> ("SidRestore");
    return xml;
}

juce::XmlElement* entry (juce::XmlElement& root, const juce::String& host)
{
    for (auto* e : root.getChildWithTagNameIterator ("C64U"))
        if (e->getStringAttribute ("host") == host)
            return e;
    return nullptr;
}

} // namespace

msid::ConfigItems load (const juce::String& host)
{
    msid::ConfigItems items;
    auto root = read();
    if (auto* e = entry (*root, host))
        for (auto* i : e->getChildWithTagNameIterator ("Item"))
            items.push_back ({ i->getStringAttribute ("name").toStdString(), i->getStringAttribute ("value").toStdString() });
    return items;
}

void save (const juce::String& host, const msid::ConfigItems& items)
{
    auto root = read();
    if (auto* e = entry (*root, host))
        root->removeChildElement (e, true);
    auto* e = root->createNewChildElement ("C64U");
    e->setAttribute ("host", host);
    for (auto& [name, value] : items)
    {
        auto* i = e->createNewChildElement ("Item");
        i->setAttribute ("name", juce::String (name));
        i->setAttribute ("value", juce::String (value));
    }
    file().getParentDirectory().createDirectory();
    root->writeTo (file());
}

void clear (const juce::String& host)
{
    auto root = read();
    if (auto* e = entry (*root, host))
    {
        root->removeChildElement (e, true);
        if (root->getNumChildElements() == 0)
            file().deleteFile();
        else
            root->writeTo (file());
    }
}

} // namespace sidrestore
