# RE-100R

Samostalni (standalone) program za **Windows 11** za **time-stretch** i **warp** audio zapisa:
mijenjanje tempa bez promjene visine tona, promjenu visine tona bez promjene tempa, te ručno
"warpanje" (poravnavanje) audio zapisa pomoću warp markera — kao u modernim DAW-ovima.

![RE-100R](docs/screenshot.png)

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

## Novo u verziji 0.4.2: Drag WAV (VST3)

U VST3 pluginu umjesto **Export** i **File** sada je gumb **Drag WAV**:

* Obrađeni zvuk – timestretch i warp točno kako ga čujete (tempo DAW-a uz DAW SYNC, pitch, formant,
  trim, fade, reverse, out gain) – renderira se sam u 24-bitni WAV, sekundu nakon zadnje promjene.
  Dok renderira, gumb pokazuje postotak; kad postane plav i piše **Drag WAV**, spreman je.
* **Povucite gumb u DAW** – na prazno mjesto u aranžmanu (nova audio traka) ili na postojeću audio
  traku.
* **Ponovni render (0.4.3):** nakon svake promjene od zadnjeg rendera gumb piše **Re-render**, a
  okrugla strelica pored njega svijetli dok novi WAV nije gotov; uz uključen automatski render plugin
  sam renderira novu verziju sekundu nakon zadnje promjene. Okrugla strelica (ili Ctrl+E) u svakom
  trenutku renderira novi WAV sa svim izmjenama. Prijašnji WAV-ovi ostaju (`..._2.wav`, `..._3.wav`),
  pa se klipovi koji su već u DAW-u ne mijenjaju.
* Desni klik na Drag WAV: render odmah / ponovno, automatsko renderiranje uklj./isklj.,
  normalizacija na -0.3 dBFS, prikaz datoteke i mape.
* Datoteke se čuvaju u `Dokumenti\RE-100R\Rendered` (DAW ih koristi i nakon povlačenja); "Collect all
  and save" u DAW-u ih kopira u projekt. Mapu povremeno očistite.
* Audio se u plugin učitava povlačenjem iz browsera DAW-a (ili Explorera) u prozor plugina; za svaki
  slučaj postoji i **Plugin → Load an audio file...**. Samostalna aplikacija i dalje ima File i Export.

## Novo u verziji 0.4: VST3 plugin

RE-100R sada postoji i kao **VST3 plugin** (instrument) – potpuno isto sučelje i sve funkcije kao
aplikacija (warp markeri, Auto-Warp, BPM i tonalitet, pitch / formant, loop, trim, fade, reverse,
metronom, Drag WAV), a reprodukcija je **sinkronizirana s DAW-om**:

* **DAW SYNC** (uključen po defaultu): tempo = tempo DAW-a (uključujući promjene i automatizaciju
  tempa), a pozicija prati transport DAW-a – play, stop, skok na drugo mjesto i DAW loop, točno na
  uzorak.
* **Start: on DAW play** (default): kad DAW krene, audio kreće od playheada u pluginu (klik u waveform
  bira mjesto), poravnat na takt DAW-a – ako DAW krene usred takta, audio krene na sljedećem taktu.
  Kad DAW stane, playhead se vrati na to mjesto.
* **Start: DAW bar N**: takt 1 audio zapisa (prva doba, vidi **Grid**) uvijek stoji na taktu N DAW-a,
  kao klip u aranžmanu.
* **Loop** (tipka L) dok DAW svira ponavlja cijeli zapis u cijelim taktovima od prve dobe (ili
  označenu loop regiju), pa svaki krug ostaje na gridu DAW-a.
* Dok DAW stoji, Play u pluginu pušta zvuk sam za sebe (preslušavanje).
* **Pitch, Formant i Out Gain** se mogu automatizirati u DAW-u.
* Cijela sesija (putanja do audio datoteke, markeri, sve postavke) sprema se u projekt DAW-a. Audio
  datoteka ostaje gdje jest – ako je premjestite, plugin pita gdje je.
* Gumb **Plugin** u zaglavlju: DAW sync, početni takt i kratko objašnjenje.

Kako ga koristiti:

1. Installer (`RE-100R-Setup-0.4.3-x64.exe`) – ostavite uključeno **VST3 plugin**. Plugin se instalira u
   standardnu VST3 mapu (`C:\Program Files\Common Files\VST3`, ili za instalaciju "samo za mene"
   `%LOCALAPPDATA%\Programs\Common\VST3`) koju pretražuju svi DAW-ovi.
2. U DAW-u ponovno skenirajte pluginove ako se RE-100R ne pojavi sam.
3. Dodajte **RE-100R** kao instrument: Ableton Live – na MIDI traku; FL Studio – Channel rack → Add;
   Cubase / Studio One / Reaper / Bitwig – instrument traka.
4. Povucite audio datoteku iz browsera DAW-a u prozor plugina, provjerite BPM, po potrebi Auto-Warp.
5. Pokrenite DAW – audio svira u tempu DAW-a, od playheada u pluginu (ili od takta zadanog sa
   **Start: DAW bar N**).
6. Kad je zvuk gotov, povucite **Drag WAV** u DAW da dobijete obrađeni sample kao audio klip.

U verziji 0.4.1: popravljeno – ako je DAW stajao daleko od početka (npr. na taktu 52), plugin je
skočio na kraj i šutio; sada po defaultu kreće od playheada u pluginu kad DAW krene.

## Novo u verziji 0.3

* Program se sada zove samo **RE-100R** (`RE-100R.exe`).
* **Windows installer** (`RE-100R-Setup-0.3.0-x64.exe`): Start izbornik, prečac na desktopu,
  `.re100r` projekti se otvaraju dvoklikom, "Open with" za audio datoteke, deinstalacija preko
  Settings → Apps. Uz installer je i prijenosna zip verzija.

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

## Preuzimanje i instalacija (Windows 11)

Na stranici [Releases](https://github.com/voyagersquare/RE-100R/releases/latest) su dvije datoteke:

* **`RE-100R-Setup-<verzija>-x64.exe`** – installer (preporučeno). Komponente: **aplikacija** i
  **VST3 plugin** (obje po defaultu, može se odabrati samo jedna). Instalira program u
  `Program Files` (ili samo za trenutnog korisnika, bez administratorskih prava), napravi prečac u
  Start izborniku i po želji na desktopu, poveže `.re100r` projekte s programom (dvoklik otvara
  projekt), doda RE-100R u "Open with" za WAV / AIFF / FLAC / MP3 / OGG i upiše se u
  **Settings → Apps** za deinstalaciju. Nova verzija se instalira preko stare (postavke ostaju).
* **`RE-100R-windows-x64-portable.zip`** – prijenosna verzija bez instalacije: raspakirati i pokrenuti
  `RE-100R.exe`; mapa `RE-100R.vst3` se može ručno kopirati u VST3 mapu.

Nije potreban Visual C++ redistributable. Installer nije digitalno potpisan, pa Windows SmartScreen pri
prvom pokretanju može prikazati upozorenje: **More info → Run anyway**.

Svaki push na GitHub automatski pokreće build (GitHub Actions, `windows-latest`) koji napravi i
testira plugin u testnom hostu i installer (tiha instalacija, test instaliranog plugina, deinstalacija); rezultat je u **Actions → "Build" run →
Artifacts**. Kad se napravi git tag oblika `v0.3.0` (s malim **v**), isti build objavi GitHub Release
s installerom i zip datotekom.

## Build na vlastitom računalu (Windows)

Potrebno: Visual Studio 2022 ili noviji (workload "Desktop development with C++"), CMake ≥ 3.24, Git.

```bash
cmake -S . -B build -A x64
```

```bash
cmake --build build --config Release --parallel
```

Program: `build\RE100R_artefacts\Release\RE-100R.exe`, plugin:
`build\RE100R_Plugin_artefacts\Release\VST3\RE-100R.vst3`.
Sve zavisnosti (JUCE, Rubber Band, Signalsmith Stretch) CMake skida sam pri prvoj konfiguraciji.

Installer (potreban [Inno Setup 6](https://jrsoftware.org/isinfo.php)): kopirati `RE-100R.exe`,
`re100r-cli.exe` (preimenovan iz `re100r_cli.exe`), mapu `RE-100R.vst3`, `README.md` i
`THIRD_PARTY_NOTICES.md` u mapu `dist`, pa:

```bash
iscc /DAppVersion=0.4.3 installer\RE-100R.iss
```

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
  audio/AudioEngine    transport, DAW sync, metri, lock-free predaja stanja audio threadu
  ui/                  tema, warp editor (markeri, trim, fade), analizator, metri, kontrole, batch prozor
  MainComponent        glavni prozor (isti u aplikaciji i u pluginu)
  plugin/              VST3 procesor i editor
tools/cli.cpp          komandna linija za render i testove (re100r-cli)
tools/plugintest.cpp   mali VST3 host koji testira plugin kao DAW (re100r-plugintest)
installer/RE-100R.iss  Windows installer (Inno Setup 6)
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
`autowarptest` (nakon Auto-Warpa udarci moraju biti na gridu), `hostsynctest` (DAW sync svih engineova:
drugi tempo, početni takt, skok, promjena tempa). `warpcheck datoteka.wav [--sub 4]` pokaže koliko je
udaraca na gridu prije i poslije Auto-Warpa. `re100r-plugintest RE-100R.vst3 [--gui]` učita plugin kao
DAW i provjeri sinkronizaciju, DAW loop, spremanje stanja, automatizaciju i sučelje.

```bash
re100r-cli synctest
```

## Licence

Pogledajte [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Ukratko: JUCE (AGPLv3 ili komercijalna
licenca) i Rubber Band (GPL ili komercijalna licenca) znače da se distribuirani program mora objaviti
pod AGPLv3 s izvornim kodom, osim ako se kupe komercijalne licence.
