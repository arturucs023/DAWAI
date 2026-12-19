# FX Grid - Integracion de plugins VST3/CLAP como nodos

## Arquitectura

- `dawgraph` no enlaza los SDK/hosts de plugins. Define el puente abstracto `FxPluginBridge`/`FxPluginBridgeFactory` en `src/graph/FxNodes.hpp`.
- `src/audio/FxPluginBridge.cpp` (en `dawlib`) implementa `Vst3FxBridge` y `ClapFxBridge` usando `daw::plugins::Vst3PluginInstance` y `ClapPluginInstance`, y registra la fabrica con `daw_register_fx_plugin_bridge()`.
- `ensureFxPluginHostBridge()` se invoca al crear un `FxGridEffectProcessor` para garantizar el enlace de `dawlib` en APIs/CLI/tests.
- El nodo `fx.plugin` guarda en `state`: `pluginFormat` (`vst3|clap`), `pluginPath`, `pluginClassId?`, `pluginStateBase64?`. La validacion rechaza campos desconocidos.

## Creacion y parametros

- `fxgrid.add_node` con `typeId="fx.plugin"` exige `pluginFormat` y `pluginPath`; escanea el plugin con `scanVst3Plugin`/`scanClapPlugin` y fija `latencySamples` a partir de `PluginInfo::latencySamples`.
- Expone hasta 8 parametros normalizados `param1..param8` (0..1) mapeados por orden a `PluginInfo::params`; se pueden ajustar con `fxgrid.set_parameter` y automatizar/modular como cualquier parametro Float.
- El plugin declara latencia y participa en PDC (compilador, `fxgrid.get_latency`, cadenas de pista/master y routing).

## Fixtures y pruebas

- `daw-test-vst.vst3`: clases `Sine` y `Latency` (latencia declarada 256 muestras). `tests/tst_fxgrid.cpp` (`t15PluginsVst3ClapNodes`) escanea el fixture, crea nodo VST3 Latency, verifica `compiledLatencySamples=256`, conecta la cadena, valida grafo y renderiza.
- `daw-test.clap`: se crea como `fx.plugin` CLAP, se conecta, valida y renderiza; el preset resultante declara dependencia `{type:"plugin", format:"clap", path}`.
- Si falta el archivo de dependencia al cargar un preset -> `FXGRID_PLUGIN_DEPENDENCY_MISSING` con `details.format/path/projectChanged=false`.
- `tests/python/test_fxgrid_sdk.py` cubre el ciclo por API/MCP con presets de plugin.

## Limites honestos

- No se garantiza compatibilidad universal con plugins comerciales; solo se afirma lo probado con los fixtures propios.
- La ruta `fx.plugin` no es RT-safe estricta: hosts y plugins pueden asignar/bloquear internamente. La prueba de 0 allocs/frees aplica a la ruta nativa sin plugins.
- Abrir el editor nativo del plugin dentro de FX Grid no esta disponible en 2B.6 (`openEditor` devuelve error explicito); el control se hace por parametros normalizados expuestos. El diseno de host/editor aislado queda para fases posteriores (2B.10/Fase 3).
- `pluginStateBase64` se conserva en `state` pero FX Grid no implementa captura de estado del plugin en 2B.6.
