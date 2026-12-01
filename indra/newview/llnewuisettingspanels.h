#pragma once
#include "llkeyboard.h"
#include <functional>
#include <memory>
#include <string>
namespace Rml
{
class DataModelConstructor;
class Element;
}
class LLNewUIWindow;
class LLNewUIPrefsSession;
class LLNewUISettingsPanels
{
public:
    LLNewUISettingsPanels();
    ~LLNewUISettingsPanels();
    bool bind(Rml::DataModelConstructor&, LLNewUIWindow*, LLNewUIPrefsSession*, std::function<void()>,
        const std::string& monitor = "");
    bool sync(const std::string& area, double now);
    bool leave();
    bool key(KEY, MASK, Rml::Element* field = nullptr);
    void debugScope(const std::string& scope);
    void debugQuery(const std::string& query);   // Settings' search handed to Debug settings' filter

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};
