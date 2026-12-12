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

## Novo u verziji 0.2.1

* **Nova detekcija tempa (BPM)** odmah pri otvaranju datoteke, kao u Ableton Liveu: radi i za kratke
  loopove (od 1 takta), točna na stotinku BPM-a i na dugim pjesmama, prepoznaje pola / dvostruki tempo
  po rasporedu kicka i snarea (backbeat) i pronalazi prvu dobu (takt 1). Loopovi se prepoznaju po
  cijelom broju taktova. Ako tempo ipak treba prepoloviti ili udvostručiti: gumbi **:2** / **x2**.
* **Novi Auto-Warp**: prati udarce kroz cijelu datoteku (beat tracking), pa radi i kad bubnjar ubrzava
  ili usporava. Svaka doba se postavi točno na grid (metronom), a podjele 1/8 i 1/16 na najjači udarac
  u blizini. Udarci koji su već na gridu ostaju netaknuti.
* Preciznije vrijeme tranzijenata (~1 ms) – i za markere koji se lijepe na udarac.

## Novo u verziji 0.2

* **Spremanje projekta** (`.re100r`): markeri, tempo, BPM i grid, pitch, formant, engine, loop, trim, fade,
  reverse i metronom. **File → Save project** (Ctrl+S) / **Save project as...** (Ctrl+Shift+S), otvaranje
  preko **File → Open** ili drag & drop. Projekt pamti i relativnu putanju do audio datoteke, pa radi i kad
  se cijela mapa premjesti; ako audio nedostaje, program ponudi da ga pronađete. Program upozori na
  nespremljene promjene prije zatvaranja ili otvaranja druge datoteke. **File → Recent** = zadnji projekti.
* **Auto-Warp** (tipka **Q**): jednim klikom poravna sve udarce na beat grid ("kvantiziranje" bubnjeva).
  Grid 1/4, 1/8 ili 1/16 i jačina 25–100 % (manje od 100 % zadržava dio "groovea"). Poništava se s Ctrl+Z.
  Izbornik **Grid**: postavljanje prve dobe (takt 1) na playhead, pola / dvostruki tempo.
* **Batch obrada** (**File → Batch processing...**, Ctrl+B, ili povucite više datoteka odjednom u prozor):
  više datoteka ili cijela mapa odjednom na isti tempo (uz "smart" half/double time) i isti tonalitet,
  dodatni pitch, engine, format i izlazna mapa. Svaka datoteka se analizira (BPM + tonalitet), a ime
  izlazne datoteke dobije sufiks npr. `_128bpm_Cm`.
* **Detekcija tonaliteta i transpozicija**: polje **KEY** u zaglavlju prikazuje detektirani tonalitet i
  tonalitet nakon pitch shifta (npr. `Am → Cm`). Klik → **Transpose to** → odabrani tonalitet; PITCH se
  postavi na najmanji potreban pomak (A-mol → C-mol = +3). Dur ↔ mol koristi paralelni (relativni)
  tonalitet, jer pitch shift ne mijenja mod. Ako detekcija pogriješi: **Source key is...**
* **Metronom / click** (**CLICK**, tipka **C**) svira na beat gridu s naglaskom na prvoj dobi, s
  vlastitom glasnoćom – za provjeru warpa. Ne ulazi u export.
* **Reverse** cijelog zapisa (reprodukcija i export); markeri, trim, fade i loop se zrcale.
* **Trim i fade in/out**: žute zastavice na dnu waveforma = početak / kraj, mali kvadratići na vrhu =
  duljina fade ina i fade outa (sinusna krivulja). Dvoklik na ručku je resetira. Izbornici **Trim**
  (trim na loop regiju, na playhead) i **Fades** (gotove duljine 5 ms – 5 s). Reprodukcija i export
  poštuju trim i fade.

## Funkcije

* Otvaranje WAV, AIFF, FLAC, MP3 i OGG datoteka (**File → Open**, Ctrl+O ili drag & drop u prozor)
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
| C | metronom (click) |
| Q | Auto-Warp (kvantiziranje na grid) |
| Ctrl+O / Ctrl+E | open / export |
| Ctrl+S / Ctrl+Shift+S | spremi projekt / spremi kao |
| Ctrl+B | batch obrada |
| Ctrl+Z / Ctrl+Y | undo / redo |
| kotačić miša | zoom, Shift+kotačić = scroll |
| 0 / + / - | zoom na cijeli zapis / zoom in / zoom out |

## Preuzimanje gotovog .exe

Svaki push na GitHub automatski pokreće build (GitHub Actions, `windows-latest`).
Gotov program se nalazi na stranici **Actions → zadnji "Build" run → Artifacts →
`RE-100R-Warp-windows-x64`**. Unutra je `RE-100R Warp.exe` – jedna datoteka, ne treba instalacija
ni Visual C++ redistributable.

Kad se napravi git tag oblika `v0.2.0`, isti build automatski objavi i GitHub Release sa zip datotekom.

## Build na vlastitom računalu (Windows)

Potrebno: Visual Studio 2022 ili noviji (workload "Desktop development with C++"), CMake ≥ 3.24, Git.

```bash
cmake -S . -B build -A x64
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
  dsp/OfflineRenderer  export (trim, fade, normalizacija)
  dsp/Analysis         detekcija tranzijenata, BPM, Auto-Warp kvantizacija, peak cache za waveform
  dsp/KeyDetection     detekcija tonaliteta (kromagram + Krumhansl-Kessler profili), transpozicija
  dsp/Batch            batch obrada jedne datoteke (analiza -> stretch/shift -> zapis)
  dsp/AudioFileIO      čitanje i atomarno zapisivanje audio datoteka
  Project              .re100r projekt (JSON)
  audio/AudioEngine    audio uređaj, transport, metri, lock-free predaja stanja audio threadu
  ui/                  tema, warp editor (markeri, trim, fade), analizator, metri, kontrole, batch prozor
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
re100r-cli batch --bpm 128 --key Cm --format wav24 --out obradeno *.wav
```

Testovi (pokreću se i na GitHub Actions): `synctest` (točnost warpa svih engineova), `enginetest`
(transport, loop, trim, metronom), `keytest` (tonalitet u svih 24 tonaliteta), `quantizetest`
(Auto-Warp na "ljudski" odsviranim udarcima), `projecttest` (spremanje / otvaranje projekta),
`bpmtest` (BPM i prva doba za house, hip-hop, DnB, rock, reggaeton, loopove i "žive" snimke),
`autowarptest` (nakon Auto-Warpa udarci moraju biti na gridu). `warpcheck datoteka.wav [--sub 4]`
pokaže koliko je udaraca na gridu prije i poslije Auto-Warpa.

```bash
re100r-cli synctest
```

## Licence

Pogledajte [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Ukratko: JUCE (AGPLv3 ili komercijalna
licenca) i Rubber Band (GPL ili komercijalna licenca) znače da se distribuirani program mora objaviti
pod AGPLv3 s izvornim kodom, osim ako se kupe komercijalne licence.
