#include "graph/FxNodes.hpp"
#include "plugins/ClapHost.hpp"
#include "plugins/Vst3Host.hpp"
#include "json/Json.hpp"
#include <algorithm>
#include <memory>
#include <string>

namespace daw::audio {

namespace {

class Vst3FxBridge final : public daw::graph::FxPluginBridge {
public:
    bool init(const json::Value& state, int sr, int maxFrames, std::string& error) {
        const json::Value* path = state.find("pluginPath");
        const json::Value* classId = state.find("pluginClassId");
        const json::Value* stateB64 = state.find("pluginStateBase64");
        if (!path || !path->isString()) { error = "fx.plugin VST3 sin pluginPath"; return false; }
        inst_ = std::make_unique<daw::plugins::Vst3PluginInstance>();
        daw::plugins::PluginInfo info;
        if (!inst_->load(path->asString(), classId && classId->isString() ? classId->asString() : std::string(),
                         sr, maxFrames, {}, stateB64 && stateB64->isString() ? stateB64->asString() : std::string(),
                         info, error))
            return false;
        info_ = std::move(info);
        return true;
    }
    void setParam(int slot, double normalizedValue) override {
        if (!inst_ || slot < 0 || slot >= static_cast<int>(info_.params.size())) return;
        inst_->setParamNormalized(info_.params[static_cast<size_t>(slot)].id,
                                  std::clamp(normalizedValue, 0.0, 1.0));
    }
    bool process(const float* in, float* out, int frames, std::string& error) override {
        if (!inst_) return false;
        return inst_->processEffect(in, out, frames, params_, 0.0, error, 120.0, 4, 4);
    }
    std::string infoJson() const override {
        using json::Value;
        Value j = Value::object();
        j.set("format", Value::str("vst3"));
        j.set("name", Value::str(info_.name));
        j.set("vendor", Value::str(info_.vendor));
        j.set("pluginId", Value::str(info_.pluginId));
        j.set("latencySamplesDeclared", Value::integer(info_.latencySamples));
        Value params = Value::array();
        size_t n = std::min<size_t>(info_.params.size(), 8);
        for (size_t i = 0; i < n; ++i) {
            Value p = Value::object();
            p.set("slot", Value::integer(static_cast<int64_t>(i + 1)));
            p.set("id", Value::integer(info_.params[i].id));
            p.set("name", Value::str(info_.params[i].name));
            params.push(std::move(p));
        }
        j.set("params", std::move(params));
        return json::stringify(j);
    }
private:
    std::unique_ptr<daw::plugins::Vst3PluginInstance> inst_;
    daw::plugins::PluginInfo info_;
    std::vector<std::pair<uint32_t, double>> params_;
};

class ClapFxBridge final : public daw::graph::FxPluginBridge {
public:
    bool init(const json::Value& state, int sr, int maxFrames, std::string& error) {
        const json::Value* path = state.find("pluginPath");
        if (!path || !path->isString()) { error = "fx.plugin CLAP sin pluginPath"; return false; }
        inst_ = std::make_unique<daw::plugins::ClapPluginInstance>();
        daw::plugins::PluginInfo info;
        if (!inst_->load(path->asString(), sr, maxFrames, {}, info, error)) return false;
        info_ = std::move(info);
        return true;
    }
    void setParam(int slot, double normalizedValue) override {
        if (!inst_ || slot < 0 || slot >= static_cast<int>(info_.params.size())) return;
        const auto& pp = info_.params[static_cast<size_t>(slot)];
        double n = std::clamp(normalizedValue, 0.0, 1.0);
        inst_->setParam(pp.id, pp.minValue + n * (pp.maxValue - pp.minValue));
    }
    bool process(const float* in, float* out, int frames, std::string& error) override {
        if (!inst_) return false;
        return inst_->processEffect(in, out, frames, events_, error);
    }
    std::string infoJson() const override {
        using json::Value;
        Value j = Value::object();
        j.set("format", Value::str("clap"));
        j.set("name", Value::str(info_.name));
        j.set("vendor", Value::str(info_.vendor));
        j.set("pluginId", Value::str(info_.pluginId));
        j.set("latencySamplesDeclared", Value::integer(info_.latencySamples));
        Value params = Value::array();
        size_t n = std::min<size_t>(info_.params.size(), 8);
        for (size_t i = 0; i < n; ++i) {
            Value p = Value::object();
            p.set("slot", Value::integer(static_cast<int64_t>(i + 1)));
            p.set("id", Value::integer(info_.params[i].id));
            p.set("name", Value::str(info_.params[i].name));
            params.push(std::move(p));
        }
        j.set("params", std::move(params));
        return json::stringify(j);
    }
private:
    std::unique_ptr<daw::plugins::ClapPluginInstance> inst_;
    daw::plugins::PluginInfo info_;
    std::vector<daw::plugins::PluginNoteEvent> events_;
};

std::unique_ptr<daw::graph::FxPluginBridge> createBridge(const json::Value& state, int sr, int maxFrames,
                                                          std::string& error) {
    const json::Value* fmt = state.find("pluginFormat");
    if (!fmt || !fmt->isString()) { error = "fx.plugin sin pluginFormat"; return nullptr; }
    if (fmt->asString() == "vst3") {
        auto b = std::make_unique<Vst3FxBridge>();
        if (!b->init(state, sr, maxFrames, error)) return nullptr;
        return b;
    }
    if (fmt->asString() == "clap") {
        auto b = std::make_unique<ClapFxBridge>();
        if (!b->init(state, sr, maxFrames, error)) return nullptr;
        return b;
    }
    error = "pluginFormat no soportado en fx.plugin: " + fmt->asString();
    return nullptr;
}

} // namespace

void daw_register_fx_plugin_bridge() {
    daw::graph::setFxPluginBridgeFactory(&createBridge);
}

} // namespace daw::audio
