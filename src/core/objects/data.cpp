#include "data.hpp"
#include <core/global/globals.hpp>
#include <fancy.hpp>

namespace Soundux::Objects
{
    Tab Data::addTab(Tab tab)
    {
        std::lock_guard lock(tabsMutex);
        tab.id = tabs.size();
        tabs.emplace_back(std::move(tab));

        if (this == &Globals::gData)
        {
            for (auto &sound : tabs.back().sounds)
            {
                Globals::gSounds->insert({sound.id, sound});
                if (sound.isFavorite)
                {
                    Globals::gFavorites->insert({sound.id, sound});
                }
            }
        }

        return tabs.back();
    }
    void Data::removeTabById(const std::uint32_t &index)
    {
        std::lock_guard lock(tabsMutex);
        if (tabs.size() > index)
        {
            if (this == &Globals::gData)
            {
                auto &tab = tabs.at(index);
                for (auto &sound : tab.sounds)
                {
                    Globals::gSounds->erase(sound.id);
                    if (sound.isFavorite)
                    {
                        Globals::gFavorites->erase(sound.id);
                    }
                }
            }

            tabs.erase(tabs.begin() + index);

            for (std::size_t i = 0; tabs.size() > i; i++)
            {
                tabs.at(i).id = i;
            }
        }
        else
        {
            Fancy::fancy.logTime().warning() << "Tried to remove non existent tab" << std::endl;
        }
    }
    void Data::setTabs(const std::vector<Tab> &newTabs)
    {
        std::lock_guard lock(tabsMutex);
        if (this == &Globals::gData)
        {
            Globals::gSounds->clear();
            Globals::gFavorites->clear();
        }

        tabs = newTabs;
        for (std::size_t i = 0; tabs.size() > i; i++)
        {
            auto &tab = tabs.at(i);
            tab.id = i;

            if (this == &Globals::gData)
            {
                for (auto &sound : tab.sounds)
                {
                    Globals::gSounds->insert({sound.id, sound});
                    if (sound.isFavorite)
                    {
                        Globals::gFavorites->insert({sound.id, sound});
                    }
                }
            }
        }
    }
    std::vector<Tab> Data::getTabs() const
    {
        std::lock_guard lock(tabsMutex);
        return tabs;
    }
    std::optional<Tab> Data::getTab(const std::uint32_t &id) const
    {
        std::lock_guard lock(tabsMutex);
        if (tabs.size() > id)
        {
            return tabs.at(id);
        }

        Fancy::fancy.logTime().warning() << "Tried to access non existent tab " << id << std::endl;
        return std::nullopt;
    }
    std::optional<std::reference_wrapper<Sound>> Data::getSound(const std::uint32_t &id)
    {
        auto scopedSounds = Globals::gSounds.scoped();
        if (scopedSounds->find(id) != scopedSounds->end())
        {
            return scopedSounds->at(id);
        }

        Fancy::fancy.logTime().warning() << "Tried to access non existent sound " << id << std::endl;
        return std::nullopt;
    }
    std::optional<Tab> Data::setTab(const std::uint32_t &id, const Tab &tab)
    {
        std::lock_guard lock(tabsMutex);
        if (tabs.size() > id)
        {
            auto &realTab = tabs.at(id);

            if (this == &Globals::gData)
            {
                for (const auto &sound : realTab.sounds)
                {
                    Globals::gSounds->erase(sound.id);
                    if (sound.isFavorite)
                    {
                        Globals::gFavorites->erase(sound.id);
                    }
                }
            }

            realTab = tab;

            if (this == &Globals::gData)
            {
                for (auto &sound : realTab.sounds)
                {
                    Globals::gSounds->insert({sound.id, sound});
                    if (sound.isFavorite)
                    {
                        Globals::gFavorites->insert({sound.id, sound});
                    }
                }
            }
            return realTab;
        }

        Fancy::fancy.logTime().warning() << "Tried to access non existent Tab " << id << std::endl;
        return std::nullopt;
    }
    Data::Data(const Data &other)
    {
        std::lock_guard otherLock(other.tabsMutex);
        tabs = other.tabs;
        isOnFavorites = other.isOnFavorites;
        width = other.width;
        height = other.height;
        soundIdCounter = other.soundIdCounter;
    }

    Data::Data(Data &&other) noexcept
    {
        std::lock_guard otherLock(other.tabsMutex);
        tabs = std::move(other.tabs);
        isOnFavorites = other.isOnFavorites;
        width = other.width;
        height = other.height;
        soundIdCounter = other.soundIdCounter;
    }

    Data &Data::operator=(Data &&other) noexcept
    {
        if (this == &other)
        {
            return *this;
        }
        set(other);
        isOnFavorites = other.isOnFavorites;
        return *this;
    }

    void Data::set(const Data &other)
    {
        if (this == &other)
        {
            return;
        }
        std::vector<Tab> copiedTabs;
        int copiedWidth = 0;
        int copiedHeight = 0;
        std::uint32_t copiedCounter = 0;
        {
            std::lock_guard otherLock(other.tabsMutex);
            copiedTabs = other.tabs;
            copiedWidth = other.width;
            copiedHeight = other.height;
            copiedCounter = other.soundIdCounter;
        }

        std::lock_guard lock(tabsMutex);
        if (this == &Globals::gData)
        {
            Globals::gSounds->clear();
            Globals::gFavorites->clear();
        }

        tabs = std::move(copiedTabs);
        width = copiedWidth;
        height = copiedHeight;
        soundIdCounter = copiedCounter;

        for (std::size_t i = 0; tabs.size() > i; i++)
        {
            auto &tab = tabs.at(i);
            tab.id = i;

            if (this == &Globals::gData)
            {
                for (auto &sound : tab.sounds)
                {
                    Globals::gSounds->insert({sound.id, sound});
                    if (sound.isFavorite)
                    {
                        Globals::gFavorites->insert({sound.id, sound});
                    }
                }
            }
        }
    }
    void Data::markFavorite(const std::uint32_t &id, bool favourite)
    {
        auto sound = getSound(id);
        if (sound)
        {
            sound->get().isFavorite = favourite;
            if (favourite)
            {
                Globals::gFavorites->insert({id, sound->get()});
            }
            else
            {
                auto scopedFavorites = Globals::gFavorites.scoped();
                if (scopedFavorites->find(id) != scopedFavorites->end())
                {
                    scopedFavorites->erase(id);
                }
            }
        }
    }
    std::vector<std::uint32_t> Data::getFavoriteIds()
    {
        auto scopedFavorites = Globals::gFavorites.scoped();

        std::vector<std::uint32_t> rtn;
        rtn.reserve(scopedFavorites->size());

        for (const auto &sound : *scopedFavorites)
        {
            rtn.emplace_back(sound.first);
        }

        return rtn;
    }
    std::vector<Sound> Data::getFavorites()
    {
        auto scopedFavorites = Globals::gFavorites.scoped();

        std::vector<Sound> rtn;
        rtn.reserve(scopedFavorites->size());

        for (const auto &sound : *scopedFavorites)
        {
            rtn.emplace_back(sound.second);
        }

        return rtn;
    }
    bool Data::doesTabExist(const std::string &path)
    {
        std::lock_guard lock(tabsMutex);
        auto it = std::find_if(tabs.begin(), tabs.end(), [&](const auto &tab) { return tab.path == path; });
        return it != tabs.end();
    }
} // namespace Soundux::Objects