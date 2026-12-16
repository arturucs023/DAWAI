#include "ui/app/PluginEditorBridge.hpp"

namespace daw::ui {

PluginEditorBridge::PluginEditorBridge(QObject* parent)
    : QObject(parent)
    , m_gate(std::make_shared<EditorGate>()) {}

PluginEditorBridge::~PluginEditorBridge() = default;

} // namespace daw::ui
