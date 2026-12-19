# FX Grid - Libreria de nodos (80 tipos reales)

Catalogo consultable con `fxgrid.list_node_types` (paginado/busqueda/categoria) y `fxgrid.describe_node_type`. Todos los tipos publicados tienen descriptor completo y runtime real (`runtimeAvailable=true`). Categorias observadas: `I/O`, `Routing`, `Dynamics`, `EQ`, `Filter`, `Time`, `Distortion`, `Modulation`, `Analysis`, `Plugin`, `Adapter`, `Control`, `DSP`, `DSP/Latency`, `DSP/Time`.

## I/O y estructura

- `fx.audio_input` (salida audio estereo del dispositivo), `fx.audio_output` (sumidero; varias instancias suman), `fx.sidechain_input` (expone sidechain externo del bloque).
- `fx.gain` (-60..24 dB), `fx.pan` (-1..1), `fx.stereo_width`, `fx.balance`, `fx.phase_invert`, `fx.mono` (estereo->mono), `fx.channel_split` (L/R mono), `fx.channel_merge` (mono->estereo), `fx.mid_side_encoder/decoder`, `fx.mid_side` (width+balance).
- `fx.splitter` (duplica a ramas `a`/`b`), `fx.mixer` (4 entradas con ganancias), `fx.crossfader` (equal-power), `fx.dry_wet` (mezcla lineal dry/wet), `fx.selector` (1 de 4), `fx.delay_compensation` (latencia declarada 0..8192 muestras).

## 18 efectos compartidos con legacy

`fx.eq` (4 bandas + HP/LP), `fx.compressor` (con puerto `sidechain` y `lookaheadMs` PDC), `fx.delay` (via seca, delay creativo), `fx.limiter`, `fx.gate`, `fx.chorus`, `fx.flanger`, `fx.phaser`, `fx.reverb` (con `predelayMs` PDC y `size` estructural), `fx.saturation`, `fx.distortion`, `fx.clipper`, `fx.stereo_imager`, `fx.transient_shaper`, `fx.multiband_compressor`, `fx.dynamic_eq`, `fx.de_esser`, `fx.tape` (wow/flutter, 5 ms fijos PDC).

## Extras DSP

- `fx.stereo_delay` (tiempos L/R, feedback/crossFeedback, mix), `fx.expander`.
- Filtros RBJ: `fx.lowpass`, `fx.highpass`, `fx.bandpass`, `fx.notch`, `fx.low_shelf`, `fx.high_shelf`, `fx.bell` (cutoff/q/gain, cutoff modulable por puerto `mod`).
- `fx.soft_clip`, `fx.hard_clip`.

## Modulacion / control

- Fuentes: `fx.constant`, `fx.lfo` (sine/triangle/square/saw, rateHz/depth, shape estructural, phase), `fx.envelope_follower` (attack/release/gain).
- Procesado: `fx.smooth`, `fx.scale`, `fx.offset`, `fx.clamp`, `fx.add`, `fx.multiply`, `fx.mod_mixer` (4 entradas).
- Los puertos `mod` aceptan senal `modulation`; cada parametro modulable declara `modulationDepth`.

## Analizadores

- `fx.peak_meter`, `fx.rms_meter`: passthrough con telemetria atomica real por bloque.
- `fx.oscilloscope`: passthrough que captura ring circular de 256 muestras reales (expuesto solo si el nodo esta presente).

## Plugin externo

- `fx.plugin`: nodo de plugin VST3/CLAP mediante hosts existentes; parametros `param1..param8` normalizados y `latencySamples` declarada. Requiere `pluginFormat`, `pluginPath`, `pluginClassId?` al crear el nodo; `fxgrid.add_node` escanea el plugin y fija la latencia. Ver `PLUGIN_GRID_INTEGRATION.md`.

## Capacidades y restricciones

Cada descriptor expone `capabilities`, `ports` (direccion, tipo de senal, canales, `multiConnection`, `unconnectedBehavior`), `parameters` (tipo, unidad, rango, defecto, escala, `requiresRecompile`, `description`), `latency`, `supportsBypass`, `restrictions`. Los nodos sin `supportsBypass` rechazan `fxgrid.set_node_bypass`.
