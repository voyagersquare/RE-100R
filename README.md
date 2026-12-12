# RE-100R Warp

Samostalni (standalone) program za **Windows 11** za **time-stretch** i **warp** audio zapisa:
mijenjanje tempa bez promjene visine tona, promjenu visine tona bez promjene tempa, te ručno
"warpanje" (poravnavanje) audio zapisa pomoću warp markera — kao u modernim DAW-ovima.

![RE-100R Warp](docs/screenshot.png)

Sučelje je tamno, u stilu modernih mixing plugina: waveform s obojenim warp markerima koji sjede na
bijeloj krivulji brzine reprodukcije, analizator spektra (ulaz/izlaz) i IN/OUT metri.

## Algoritmi (engine)

Program ima četiri enginea koja se biraju u padajućem izborniku u headeru:

| Engine | Biblioteka | Za što |
|---|---|---|
| **Pro · R3** (zadano) | Rubber Band Library v4, R3 "Finer" | Najviša kvaliteta – glazba, vokali, cijeli mixevi |
| **Transient · R3** | Rubber Band R3, kratki prozor | Bubnjevi i perkusije, oštriji tranzijenti |
| **Classic · R2** | Rubber Band R2 "Faster" | Klasični algoritam, mala potrošnja CPU-a |
| **Fast · Signalsmith** | Signalsmith Stretch (MIT) | Moderan spektralni algoritam, vrlo mala potrošnja CPU-a |

Rubber Band R3 je trenutno najkvalitetniji open-source algoritam za time-stretch i pitch-shift
(koristi se u Ardouru, Audacityju, Mixxxu, Sonic Visualiseru...). Signalsmith Stretch je odličan
za umjerena rastezanja (0.75×–1.5×) i pitch-shift.

**Warp je sample-točan:** svi engineovi rade u "streaming" načinu u kojem warp mapa određuje točno
koji izvorni uzorak mora zvučati u kojem trenutku izlaza. Ugrađeni test (`re100r-cli synctest`)
rasteže click-track s jakim warpom i mjeri odstupanje klikova od markera – prosjek je oko 3–6 ms
za sve engineove. Export koristi potpuno isti put kao reprodukcija, pa datoteka zvuči identično
onome što ste čuli.

## Funkcije (verzija 0.1)

* Otvaranje WAV, AIFF, FLAC, MP3 i OGG datoteka (gumb **Open**, Ctrl+O ili drag & drop u prozor)
* **TEMPO** 25 %–400 % i **SOURCE / TARGET BPM** (automatska detekcija BPM-a i beat grida)
* **PITCH** ±24 polutona, **FORMANT** ±12 polutona, **KEEP** = očuvanje formanata (prirodniji vokali)
* **Warp markeri**
  * dvoklik = novi marker (automatski se "zalijepi" na najbliži tranzijent)
  * povlačenje markera = rastezanje segmenata lijevo i desno od njega (snap na beat grid, Alt isključuje snap)
  * Shift + povlačenje = pomicanje zvuka ispod markera
  * dvoklik na marker ili Delete = brisanje
  * desni klik: markeri na svim tranzijentima, reset markera, loop segmenta, brisanje svih...
* Bijela krivulja prikazuje stvarnu brzinu reprodukcije (1x = original), skala ×2 / ×4 / ×8
* Detekcija tranzijenata (oznake na vrhu i dnu waveforma)
* **Loop** (povucite u gornjem ravnalu za loop regiju), **Bypass** (slušanje originala)
* Undo / Redo za sve izmjene markera
* Analizator spektra (izlaz plavo, ulaz sivo) i IN/OUT peak metri
* **Export** u WAV 16/24/32-float, AIFF 24, FLAC 24, s opcijom normalizacije
* **Settings** – izbor audio uređaja (WASAPI / DirectSound / ASIO ako je dostupan drajver)

### Prečaci

| Tipka | Akcija |
|---|---|
| Space | play / pause |
| Enter | stop i povratak |
| L / B | loop / bypass |
| Ctrl+O / Ctrl+E | open / export |
| Ctrl+Z / Ctrl+Y | undo / redo |
| kotačić miša | zoom, Shift+kotačić = scroll |
| 0 / + / - | zoom na cijeli zapis / zoom in / zoom out |

## Preuzimanje gotovog .exe

Svaki push na GitHub automatski pokreće build (GitHub Actions, `windows-latest`).
Gotov program se nalazi na stranici **Actions → zadnji "Build" run → Artifacts →
`RE-100R-Warp-windows-x64`**. Unutra je `RE-100R Warp.exe` – jedna datoteka, ne treba instalacija
ni Visual C++ redistributable.

Kad se napravi git tag oblika `v0.1.0`, isti build automatski objavi i GitHub Release sa zip datotekom.

## Build na vlastitom računalu (Windows)

Potrebno: Visual Studio 2022 (workload "Desktop development with C++"), CMake ≥ 3.24, Git.

```bash
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
```

```bash
cmake --build build --config Release --parallel
```

Program: `build\RE100R_artefacts\Release\RE-100R Warp.exe`.
Sve zavisnosti (JUCE, Rubber Band, Signalsmith Stretch) CMake skida sam pri prvoj konfiguraciji.

Linux (za razvoj) radi isto, uz pakete `libasound2-dev libx11-dev libxrandr-dev libxinerama-dev
libxcursor-dev libfreetype-dev libfontconfig1-dev libgl1-mesa-dev`.

## Struktura koda

```
Source/
  dsp/WarpMap          warp markeri i preslikavanje izvor <-> izlaz
  dsp/StretchEngines   Rubber Band R3/R2 i Signalsmith engine (streaming, warp-točni)
  dsp/OfflineRenderer  export
  dsp/Analysis         detekcija tranzijenata, BPM, peak cache za waveform
  audio/AudioEngine    audio uređaj, transport, metri, lock-free predaja stanja audio threadu
  ui/                  tema, warp editor, analizator, metri, kontrole
  MainComponent        glavni prozor
tools/cli.cpp          komandna linija za render i testove (re100r-cli)
```

`re100r-cli` primjeri:

```bash
re100r-cli render ulaz.wav izlaz.wav --engine pro --speed 1.25 --pitch -2 --marker 4.0:4.3
```

```bash
re100r-cli analyse ulaz.wav
```

```bash
re100r-cli synctest
```

## Licence

Pogledajte [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Ukratko: JUCE (AGPLv3 ili komercijalna
licenca) i Rubber Band (GPL ili komercijalna licenca) znače da se distribuirani program mora objaviti
pod AGPLv3 s izvornim kodom, osim ako se kupe komercijalne licence.
