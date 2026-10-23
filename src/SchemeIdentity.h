#pragma once
#include "SchemeImport.h"
#include <string>

namespace SchemeIdentity
{
    enum class Origin
    {
        Custom,
        Preset,
        File
    };

    inline std::string fileCaption(std::string name)
    {
        if (name.size() >= 4)
        {
            auto extension = name.substr(name.size() - 4);
            for (auto& c : extension)
                if (c >= 'A' && c <= 'Z')
                    c += 32;
            if (extension == ".wsc")
                name.resize(name.size() - 4);
        }
        return name;
    }

    // UI identity belongs to this controller; it never changes the received CScheme.
    struct State
    {
        Origin origin = Origin::Custom;
        std::string name;
        SchemeImport::Bytes basis{};
        bool alreadyModified = false;

        void set(Origin kind, const std::string& label, const SchemeImport::Bytes& bytes,
            bool modified = false)
        {
            origin = kind;
            name = label;
            basis = bytes;
            alreadyModified = modified;
        }

        bool modified(const SchemeImport::Bytes& received) const
        {
            return alreadyModified || received != basis;
        }

        void observe(const SchemeImport::Bytes& received)
        {
            if (received != basis)
                alreadyModified = true;
        }

        std::string label(const SchemeImport::Bytes& received, const std::string& custom) const
        {
            if (origin == Origin::Custom)
                return custom;
            if (!modified(received))
                return origin == Origin::File ? fileCaption(name) : name;
            return origin == Origin::Preset ? name + " *" : custom;
        }

        bool fileLabel(const SchemeImport::Bytes& received) const
        {
            return origin == Origin::File && !modified(received);
        }

        bool replaceOnInput(const SchemeImport::Bytes& received) const
        {
            return !fileLabel(received);
        }
    };
}
