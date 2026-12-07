// SPDX-License-Identifier: GPL-3.0-or-later
#include "spellbackend.h"

#include <windows.h>
#include <objbase.h>
#include <spellcheck.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

namespace {

LPCWSTR wide(const QString &text)
{
    return reinterpret_cast<LPCWSTR>(text.utf16());
}

// The strings of a list, freed as they are read
QStringList strings(IEnumString *list)
{
    QStringList out;
    LPOLESTR item = nullptr;
    while (list && list->Next(1, &item, nullptr) == S_OK) {
        out << QString::fromWCharArray(item);
        CoTaskMemFree(item);
        item = nullptr;
    }
    return out;
}

// Windows' spell checker (ISpellChecker, Windows 8 and later): the
// dictionaries of the languages added to Windows, with the words the user
// added there. Nothing is added to them from here.
class WindowsSpellBackend final : public SpellBackend
{
public:
    WindowsSpellBackend()
    {
        // The thread of the interface has COM already (Qt's OleInitialize),
        // that of a test may not
        m_uninitialize = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
        if (FAILED(CoCreateInstance(__uuidof(SpellCheckerFactory), nullptr, CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(&m_factory))))
            m_factory.Reset();
    }

    ~WindowsSpellBackend() override
    {
        m_checker.Reset();
        m_factory.Reset();
        if (m_uninitialize)
            CoUninitialize();
    }

    bool valid() const { return m_factory.Get() != nullptr; }

    QStringList languages() const override
    {
        ComPtr<IEnumString> tags;
        if (FAILED(m_factory->get_SupportedLanguages(&tags)))
            return {};
        return strings(tags.Get());
    }

    bool setLanguage(const QString &tag) override
    {
        m_checker.Reset();
        BOOL supported = FALSE;
        if (FAILED(m_factory->IsSupported(wide(tag), &supported)) || !supported)
            return false;
        return SUCCEEDED(m_factory->CreateSpellChecker(wide(tag), &m_checker)) && m_checker.Get() != nullptr;
    }

    bool isCorrect(const QString &word) override
    {
        ComPtr<IEnumSpellingError> errors;
        if (!m_checker || FAILED(m_checker->Check(wide(word), &errors)) || !errors)
            return true;
        ComPtr<ISpellingError> error;
        return errors->Next(&error) != S_OK;
    }

    QStringList suggestions(const QString &word) override
    {
        ComPtr<IEnumString> list;
        if (!m_checker || FAILED(m_checker->Suggest(wide(word), &list)))
            return {};
        return strings(list.Get());
    }

private:
    ComPtr<ISpellCheckerFactory> m_factory;
    ComPtr<ISpellChecker> m_checker;
    bool m_uninitialize = false;
};

} // namespace

std::unique_ptr<SpellBackend> SpellBackend::createSystem()
{
    auto backend = std::make_unique<WindowsSpellBackend>();
    if (!backend->valid())
        return nullptr;
    return backend;
}
