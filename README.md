# MediAudio (VST3 · Windows · Reaper)

Afinador de sala: mide la respuesta de tu sala con ruido rosa y un micrófono, la muestra
en un RTA de 1/3 de octava y corrige los picos con un EQ gráfico de 31 bandas.

## Compilar (Windows)
1. Instala **Visual Studio 2022** (carga "Desarrollo para el escritorio con C++"), **CMake** y **Git**.
2. Doble clic en `build.bat` (descarga JUCE 8.0.4 automáticamente la primera vez).
3. Copia `build\MediAudio_artefacts\Release\VST3\MediAudio.vst3` a `C:\Program Files\Common Files\VST3\`.
4. En Reaper: Preferences → Plug-ins → VST → *Re-scan*.

## Uso en Reaper
1. Crea una pista bus **"PA"** (la que va hacia tus altavoces) con **4 canales** y pon MediAudio en su FX chain, al final.
   Enruta ahí las pistas de tu mezcla en vez de enviarlas directo al Master.
2. Crea una pista con tu **micrófono de medición** (entrada del interfaz, monitor de entrada activado)
   y añade un envío a la pista PA con destino **canal 3** (Audio: Mono source → 3).
3. Reaper en **Play** (o con *Run FX when stopped* activo, que viene por defecto).
4. En MediAudio: Entrada = *Micrófono*, pulsa **Medir la sala** (12 s). Se emite ruido rosa por las salidas,
   se promedia lo que capta el micro y el EQ se ajusta solo.
5. Usa **Ruido rosa** para comprobar el resultado; ajusta *Curva objetivo* e *Intensidad*, o toca las barras a mano.

Consejos: micrófono de medición omnidireccional, a la altura de los oídos, en la posición de escucha;
empieza con el ruido bajo (-50 dB) y sube la ganancia del micro hasta que el nivel marque "correcto".
