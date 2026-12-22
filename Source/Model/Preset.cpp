#include "Preset.h"

#include <algorithm>
#include <cmath>

#include "../Constants.h"
#include "Ids.h"

namespace flowermachine
{

Preset::Preset()
    : state (ids::FlowerPreset)
{
    state.setProperty (ids::schemaVersion, PRESET_SCHEMA_VERSION, nullptr);
    addPage ("Page 1");
}

Preset::Preset (juce::ValueTree existingState)
    : state (std::move (existingState))
{
}

//==============================================================================
int Preset::getNumPages() const
{
    return state.getNumChildren();
}

juce::ValueTree Preset::getPage (int index) const
{
    return state.getChild (index);
}

juce::String Preset::getPageName (int index) const
{
    return getPage (index)[ids::name].toString();
}

void Preset::setPageName (int index, const juce::String& newName)
{
    if (auto page = getPage (index); page.isValid())
        page.setProperty (ids::name, newName, nullptr);
}

bool Preset::addPage (const juce::String& name)
{
    if (getNumPages() >= MAX_PAGES)
        return false;

    juce::ValueTree page (ids::Page);
    page.setProperty (ids::name, name, nullptr);
    state.appendChild (page, nullptr);
    return true;
}

void Preset::removePage (int index)
{
    if (getNumPages() > 1 && juce::isPositiveAndBelow (index, getNumPages()))
        state.removeChild (index, nullptr);
}

void Preset::movePage (int from, int to)
{
    const int numPages = getNumPages();

    if (from != to && juce::isPositiveAndBelow (from, numPages) && juce::isPositiveAndBelow (to, numPages))
        state.moveChild (from, to, nullptr);
}

int Preset::pageIndexOf (const juce::ValueTree& page) const
{
    return state.indexOf (page);
}

//==============================================================================
juce::ValueTree Preset::getCart (int page, int cell) const
{
    for (const auto& child : getPage (page))
        if (child.hasType (ids::Cart) && (int) child[ids::cell] == cell)
            return child;

    return {};
}

juce::ValueTree Preset::getOrCreateCart (int page, int cell)
{
    if (auto existing = getCart (page, cell); existing.isValid())
        return existing;

    auto pageTree = getPage (page);

    if (! pageTree.isValid())
        return {};

    juce::ValueTree cart (ids::Cart);
    cart.setProperty (ids::cell, cell, nullptr);
    pageTree.appendChild (cart, nullptr);
    return cart;
}

void Preset::removeCart (int page, int cell)
{
    auto pageTree = getPage (page);
    auto cart = getCart (page, cell);

    if (pageTree.isValid() && cart.isValid())
        pageTree.removeChild (cart, nullptr);
}

void Preset::moveCart (int page, int fromCell, int toCell)
{
    if (fromCell == toCell || ! juce::isPositiveAndBelow (toCell, CARTS_PER_PAGE))
        return;

    // Both looked up before either moves: once the first has its new cell, two carts claim it.
    auto moving = getCart (page, fromCell);
    auto displaced = getCart (page, toCell);

    if (! moving.isValid())
        return;

    moving.setProperty (ids::cell, toCell, nullptr);

    if (displaced.isValid())
        displaced.setProperty (ids::cell, fromCell, nullptr);
}

int Preset::cellOf (const juce::ValueTree& cart)
{
    return (int) cart[ids::cell];
}

juce::File Preset::resolveFile (const juce::ValueTree& cart, const juce::File& presetFile)
{
    const auto absolutePath = cart[ids::path].toString();
    const juce::File absolute = juce::File::isAbsolutePath (absolutePath) ? juce::File (absolutePath) : juce::File();

    if (absolute.existsAsFile())
        return absolute;

    const auto relative = cart[ids::relPath].toString();

    if (relative.isNotEmpty() && presetFile != juce::File())
    {
        const auto viaRelative = presetFile.getParentDirectory().getChildFile (relative);

        if (viaRelative.existsAsFile())
            return viaRelative;
    }

    return absolute;
}

std::vector<double> Preset::cuesOf (const juce::ValueTree& cart)
{
    std::vector<double> cues;

    for (const auto& token : juce::StringArray::fromTokens (cart[ids::cues].toString(), " ", {}))
        if (const double at = token.getDoubleValue(); token.isNotEmpty() && std::isfinite (at) && at >= 0.0)
            cues.push_back (at);

    std::sort (cues.begin(), cues.end());
    cues.resize (juce::jmin (cues.size(), (size_t) MAX_CUES));
    return cues;
}

void Preset::setCues (juce::ValueTree cart, std::vector<double> cues)
{
    std::sort (cues.begin(), cues.end());
    juce::StringArray tokens;

    for (const auto at : cues)
        if (tokens.size() < MAX_CUES)
            tokens.add (juce::String (juce::jmax (0.0, at), 5));

    if (tokens.isEmpty())
        cart.removeProperty (ids::cues, nullptr);
    else
        cart.setProperty (ids::cues, tokens.joinIntoString (" "), nullptr);
}

void Preset::setCartFile (juce::ValueTree cart, const juce::File& file, const juce::File& presetFile, bool keepTitle)
{
    const bool anotherSound = ! keepTitle && resolveFile (cart, presetFile) != file;

    cart.setProperty (ids::path, file.getFullPathName(), nullptr);
    cart.setProperty (ids::relPath,
                      presetFile != juce::File() ? file.getRelativePathFrom (presetFile.getParentDirectory())
                                                 : juce::String(),
                      nullptr);

    // After the path, so that whoever is listening has let go of the old file by now: a pad that
    // is sounding must not have its trim taken away from under it.
    if (anotherSound)
        for (const auto& property : { ids::startSec, ids::endSec, ids::cues })
            cart.removeProperty (property, nullptr);

    if (! keepTitle || cart[ids::title].toString().isEmpty())
        cart.setProperty (ids::title, file.getFileNameWithoutExtension(), nullptr);
}

//==============================================================================
std::unique_ptr<Preset> Preset::load (const juce::File& file, juce::String& error)
{
    const auto xml = juce::XmlDocument::parse (file);

    if (xml == nullptr)
    {
        error = "Not a readable preset file";
        return nullptr;
    }

    auto tree = juce::ValueTree::fromXml (*xml);

    if (! tree.hasType (ids::FlowerPreset))
    {
        error = "Not a FlowerMachine preset";
        return nullptr;
    }

    const int version = tree.getProperty (ids::schemaVersion, 1);

    if (version > PRESET_SCHEMA_VERSION)
    {
        error = "Saved by a newer FlowerMachine (schema " + juce::String (version) + ")";
        return nullptr;
    }

    // Migration chain goes here once a schema 2 exists.

    for (const auto& child : tree)
    {
        if (! child.hasType (ids::Page))
        {
            error = "Invalid preset structure";
            return nullptr;
        }
    }

    if (tree.getNumChildren() > MAX_PAGES)
    {
        error = "More than " + juce::String (MAX_PAGES) + " pages";
        return nullptr;
    }

    tree.setProperty (ids::schemaVersion, PRESET_SCHEMA_VERSION, nullptr);

    std::unique_ptr<Preset> preset (new Preset (tree));

    // Two carts in one cell can only come from a file edited by hand. Every lookup finds the
    // first, so the others go: left in, they would lend it their gain, colour and title.
    for (int page = 0; page < preset->getNumPages(); ++page)
    {
        auto pageTree = preset->getPage (page);

        for (int i = pageTree.getNumChildren(); --i >= 0;)
            if (const auto child = pageTree.getChild (i); child.hasType (ids::Cart) && preset->getCart (page, cellOf (child)) != child)
                pageTree.removeChild (i, nullptr);
    }

    if (preset->getNumPages() == 0)
        preset->addPage ("Page 1");

    return preset;
}

bool Preset::save (const juce::File& destination, const juce::File& currentFile, juce::String& error)
{
    const auto folder = destination.getParentDirectory();

    // Rebased on a copy, and taken over only once it is on disk: a save that fails must not
    // leave the open preset with paths relative to a folder it never reached.
    auto written = state.createCopy();

    for (auto page : written)
    {
        for (auto cart : page)
        {
            if (! cart.hasType (ids::Cart))
                continue;

            // Rebase on where the file ACTUALLY is, never on the stored absolute path:
            // after the preset and its library have been moved together that path is dead,
            // and rebasing relPath on it would point both properties at nothing and lose
            // every cart on the next launch.
            const auto resolved = resolveFile (cart, currentFile);

            if (! resolved.existsAsFile())
            {
                // A missing cart keeps both hints for a later Relocate. The relative one is
                // still pointed at the same place from the folder the preset is going to, or
                // the file would be found by the original and not by the copy once it is back.
                if (const auto relative = cart[ids::relPath].toString(); relative.isNotEmpty() && currentFile != juce::File())
                    cart.setProperty (ids::relPath,
                                      currentFile.getParentDirectory().getChildFile (relative).getRelativePathFrom (folder),
                                      nullptr);

                continue;
            }

            cart.setProperty (ids::path, resolved.getFullPathName(), nullptr);
            cart.setProperty (ids::relPath, resolved.getRelativePathFrom (folder), nullptr);
        }
    }

    written.setProperty (ids::name, destination.getFileNameWithoutExtension(), nullptr);

    const auto xml = written.createXml();

    if (xml == nullptr || ! xml->writeTo (destination))
    {
        error = "Could not write " + destination.getFullPathName();
        return false;
    }

    // Property by property, never by replacing nodes: others hold on to a cart by its node.
    state.copyPropertiesFrom (written, nullptr);

    for (int page = 0; page < written.getNumChildren(); ++page)
        for (int cart = 0; cart < written.getChild (page).getNumChildren(); ++cart)
            state.getChild (page).getChild (cart).copyPropertiesFrom (written.getChild (page).getChild (cart), nullptr);

    return true;
}

} // namespace flowermachine
