# UX/UI tervezés — Teljes tananyag és tervezési kézikönyv (PTE MIK)

> **Forrás:** https://pte-mik.github.io/info/ux-ui-hu/  
> **Szerző:** Laborci Gergely (UP FEIT — Computer Science / BookMD)  
> **Feldolgozott oldalak:** 66 oldal (bevezető, 2 kurzus-erőforrás, valamint az 1–10. fejezet áttekintői, elméleti/Figma leckéi és házi feladatai; a fejezetvégi kvízek a kérésnek megfelelően kihagyva)  
> **Kapcsolódó ULA tervek:** [`internal/webui/webui.go`](../internal/webui/webui.go) | [FigJam: UX Kutatás, Brief és IA (`1., 2., 4., 5. fejezet`)](https://www.figma.com/board/Ztm6iIYTAKTuE2SPQOEb7h) | [Figma Design 1: Audit, Wireframe és Design System (`3., 6., 8., 9. fejezet`)](https://www.figma.com/design/OqHt6CWsPgd2M8RQSxqZyF) | [Figma Design 2: Prototípus, Iteráció és Prezentáció (`7–10. fejezet`)](https://www.figma.com/design/EhIHDJ70C06bBVCRrqBB4L) | [Angol Hi-Fi Áttekintő (`v1`)](https://www.figma.com/design/PRf78GJhIwgozixTkwxAyI)

---

## Alkalmazás a UserLevelAssistant (`ulad`) Web Dashboardra

| Tananyag fejezet | Fő UX/UI fókusz | Kapcsolódó ULA Web Dashboard & Figma/FigJam elem |
| :--- | :--- | :--- |
| **1. UX, UI és termékgondolkodás** | Célok, korlátok, problémakeretezés, FigJam | [FigJam Zóna 1 (`Ztm6iIYTAKTuE2SPQOEb7h`)](https://www.figma.com/board/Ztm6iIYTAKTuE2SPQOEb7h): 1 mondatos probléma, cél/korlát, sikerkritérium, feltételezési térkép |
| **2. Felhasználói kutatás** | Interjú, insight, persona, user journey | [FigJam Zóna 2 (`Ztm6iIYTAKTuE2SPQOEb7h`)](https://www.figma.com/board/Ztm6iIYTAKTuE2SPQOEb7h): kutatási terv, R1–R3 affinity map nyilakkal + 2 insight, Dávid persona, 5 szakaszos journey |
| **3. Használhatóság és akadálymentesség** | Nielsen-heurisztikák, WCAG, hibák, etika | [Figma Design 1 — `01 Audit` (`OqHt6CWsPgd2M8RQSxqZyF`)](https://www.figma.com/design/OqHt6CWsPgd2M8RQSxqZyF): 6 annotált lelet (WCAG 1.4.3/2.1.1/1.4.1 + 3.4 megtévesztő minta), 6-állapot lista |
| **4. Projektindítás és problémafeltárás** | Brief, érintettek, user story, HMW, mátrix | [FigJam Zóna 3 (`Ztm6iIYTAKTuE2SPQOEb7h`)](https://www.figma.com/board/Ztm6iIYTAKTuE2SPQOEb7h): projektbrief kizárásokkal, érintettek, 4 HMW, 9 ötlet, 2×2 prioritási mátrix |
| **5. Információarchitektúra és feladatfolyamok** | Sitemap, címkézés, user flow, kivételek | [FigJam Zóna 4 (`Ztm6iIYTAKTuE2SPQOEb7h`)](https://www.figma.com/board/Ztm6iIYTAKTuE2SPQOEb7h): tartalomleltár, 3 fős kártyarendezés, sitemap, user flow 4 kivétellel (`401`/`503`/`Deny`/`429`) |
| **6. Wireframe és vizuális hierarchia** | Low-fi vázlat, Auto Layout, rács, tipográfia | [Figma Design 1 — `02 Wireframe` (`OqHt6CWsPgd2M8RQSxqZyF`)](https://www.figma.com/design/OqHt6CWsPgd2M8RQSxqZyF): szürkeárnyalatos Auto Layout `WF-01..WF-06` + üres/hiba állapotok + `WF-03M` (390px mobil), annotációk a `02 Jegyzetek` oldalon |
| **7. Interakció és prototípus** | Affordancia, állapotok, mikrointerakciók | [Figma Design 2 — `07 Prototípus` (`EhIHDJ70C06bBVCRrqBB4L`)](https://www.figma.com/design/EhIHDJ70C06bBVCRrqBB4L): összekötött prototípus (P-01..P-07, overlay dialógus, toast), fő folyamat: „Tier C döntés (Dávid)” + [Angol Hi-Fi v1](https://www.figma.com/design/PRf78GJhIwgozixTkwxAyI) |
| **8. Használhatósági tesztelés** | Tesztcél, moderálás, súlyosság, mini UI-irányelv | [Figma Design 2 — `08 Teszt` (`EhIHDJ70C06bBVCRrqBB4L`)](https://www.figma.com/design/EhIHDJ70C06bBVCRrqBB4L): tesztterv, súlyosság szerinti leletek + [Design 1 — `03 Mini UI-irányelv`](https://www.figma.com/design/OqHt6CWsPgd2M8RQSxqZyF): 4 változógyűjtemény (Sötét/Világos), 9 `TextStyle`, kontraszt-szabályok |
| **9. Iteráció és validáció** | Hipotézisek, döntési napló, komponensek, handoff | [Figma Design 1 — `03 Design system` (`OqHt6CWsPgd2M8RQSxqZyF`)](https://www.figma.com/design/OqHt6CWsPgd2M8RQSxqZyF): 8 `COMPONENT_SET` variánskészlet + példányokból épített képernyők; [Design 2 — `09 Döntésnapló` és `09 Handoff`](https://www.figma.com/design/EhIHDJ70C06bBVCRrqBB4L) |
| **10. Projektprezentáció és portfólió** | Design story, bizonyíték, narratíva | [`plans/presentation/`](presentation/README.md) 10 perces előadás + 5 perces élő demó; Figma `1920×1080` diák: [Design 2 — `10 Prezentáció`](https://www.figma.com/design/EhIHDJ70C06bBVCRrqBB4L) (8 dia + 2 tartalék, előadói jegyzetekkel) |

---

## Tartalomjegyzék

- [Kurzus áttekintés (Főoldal)](#kurzus-áttekintés-főoldal)
- [Kurzus-erőforrások (Órai munka és Értékelés)](#kurzus-erőforrások)
- [1. fejezet — UX, UI és termékgondolkodás](#1-fejezet-ux-ui-és-termékgondolkodás)
  - UX, UI és termékgondolkodás
  - UX, UI és szolgáltatásélmény
  - Felhasználói cél, szervezeti cél és korlát
  - Problémakeretezés és sikerkritérium
  - Figma – FigJam alapok
  - Házi feladat – Ötletkeresés és problémafeltárás
- [2. fejezet — Felhasználói kutatás](#2-fejezet-felhasználói-kutatás)
  - Felhasználói kutatás
  - Kutatási kérdés és módszerválasztás
  - Interjú és megfigyelés
  - Insightok, persona és user journey
  - Figma – FigJam: affinity map és journey map
  - Házi feladat – Felhasználói kutatás, persona és user journey
- [3. fejezet — Használhatóság és akadálymentesség](#3-fejezet-használhatóság-és-akadálymentesség)
  - Használhatóság és akadálymentesség
  - Használhatósági alapelvek
  - Inkluzív tervezés és WCAG
  - Hibák, visszajelzés és állapotok
  - Megtévesztő minták és tervezési etika
  - Figma – Annotált használhatósági audit
  - Házi feladat – Használhatósági és akadálymentességi audit
- [4. fejezet — Projektindítás és problémafeltárás](#4-fejezet-projektindítás-és-problémafeltárás)
  - Projektindítás és problémafeltárás
  - Projektbrief és érintettek
  - Célfelhasználó, igény és user story
  - Problémaállítás, ötletelés és priorizálás
  - Figma – FigJam: HMW-kérdések és prioritási mátrix
  - Házi feladat – Problémadefiniálás és lehetőségkeresés
- [5. fejezet — Információarchitektúra és feladatfolyamok](#5-fejezet-információarchitektúra-és-feladatfolyamok)
  - Információarchitektúra és feladatfolyamok
  - Tartalom, címkézés és sitemap
  - Navigáció és keresés
  - User flow és kivételes állapotok
  - Figma – FigJam: sitemap, kártyarendezés és user flow
  - Házi feladat – Információs architektúra és user flow
- [6. fejezet — Wireframe és vizuális hierarchia](#6-fejezet-wireframe-és-vizuális-hierarchia)
  - Wireframe és vizuális hierarchia
  - Low-fi gondolkodás és képernyővázlat
  - Hierarchia, elrendezés és szöveg
  - Szín, tipográfia és rács
  - Komponensek és reszponzív állapotok
  - Figma – Felület, frame-ek, wireframe és Auto Layout
  - Házi feladat – Low-fidelity wireframe
- [7. fejezet — Interakció és prototípus](#7-fejezet-interakció-és-prototípus)
  - Interakció és prototípus
  - Interakciós minták, affordanciák és jelzők
  - Prototípushűség és forgatókönyv
  - Mikrointerakciók és átmenetek
  - Figma – Prototípus és interakciók
  - Házi feladat – Kattintható prototípus és első visszajelzés
- [8. fejezet — Használhatósági tesztelés](#8-fejezet-használhatósági-tesztelés)
  - Használhatósági tesztelés
  - Tesztcél, résztvevő és etika
  - Feladatok, moderálás és mérőszámok
  - Leletek, súlyosság és priorizálás
  - Figma – Változók, stílusok és mini UI-irányelv
  - Házi feladat – Használhatósági teszt, leletek és mini UI-irányelv
- [9. fejezet — Iteráció és validáció](#9-fejezet-iteráció-és-validáció)
  - Iteráció és validáció
  - Hipotézisek és döntési napló
  - Javítási ciklus és kompromisszumok
  - Eredmények és következő lépés
  - Átadás a fejlesztésnek
  - Figma – Komponensek, variánsok és mini design system
  - Házi feladat – Iteráció, komponensek és mini design system
- [10. fejezet — Projektprezentáció és portfólió](#10-fejezet-projektprezentáció-és-portfólió)
  - Projektprezentáció és portfólió
  - Design story és bizonyíték
  - Bemutató szerkezete és vizuális narratíva
  - Portfólióeset és reflektív lezárás
  - Figma – A projekt bemutatása
  - Házi feladat – Projektprezentáció

---

## Kurzus áttekintés (Főoldal)

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/

### UX/UI tervezés

A tárgy a felhasználóközpontú digitális termékek tervezésének teljes folyamatát mutatja be egyetlen, féléven át fejlesztett projekt példáján: a felhasználói kutatástól és a problémafeltárástól az információarchitektúrán, a drótvázakon és a prototípuson át a használhatósági tesztelésig, az iterációig és a portfólió-prezentációig.

A félév során a hallgatók megismerik a UX és a UI kapcsolatát, a kutatási módszereket (interjú, megfigyelés, persona, user journey), a használhatóság és az akadálymentesség alapelveit, a megtévesztő minták elkerülését, valamint a tervezési döntések bizonyítékokkal történő megalapozását. Az elméleti ismeretek gyakorlati alkalmazása a Figma és a FigJam eszközeivel történik: a hallgatók affinity mapet, sitemapet és user flow-t készítenek, wireframe-eket és interaktív prototípust építenek, végül komponensekből álló mini design systemet alakítanak ki, és a tervet a fejlesztésnek átadható formába hozzák.

### UX, UI és termékgondolkodás

Ebben a fejezetben tisztázzuk, mi az élmény, mi a felület, és miért nem ugyanaz a kettő. Megnézzük, hogyan ütközik a felhasználó, a szervezet és a technikai környezet célja, majd megtanulunk egy hétköznapi digitális helyzetből tervezhető, mérhető problémát fogalmazni. A fejezet végén egy FigJam-boardon rögzíted a saját projektötleted kiindulópontját.

- [UX, UI és szolgáltatásélmény](https://pte-mik.github.io/info/ux-ui-hu/content/01/01-01-ux-ui-and-service-experience/)
- [Felhasználói cél, szervezeti cél és korlát](https://pte-mik.github.io/info/ux-ui-hu/content/01/01-02-goals-and-constraints/)
- [Problémakeretezés és sikerkritérium](https://pte-mik.github.io/info/ux-ui-hu/content/01/01-03-problem-framing-and-success/)
- [Figma – FigJam alapok](https://pte-mik.github.io/info/ux-ui-hu/content/01/01-04-figma-figjam/)

### Felhasználói kutatás

Mielőtt megoldást tervezünk, meg kell értenünk az emberek helyzetét, célját és jelenlegi kerülőútjait. A fejezet megmutatja, hogyan alakítható a tervezési bizonytalanság kutatási kérdéssé, hogyan vezethető etikus és nem sugalmazó interjú, és hogyan lesz a nyers jegyzetekből bizonyítékokra épülő insight, persona és user journey. A gyakorlati lecke a FigJam-ben rendezett kutatási anyag elkészítését segíti.

- [Kutatási kérdés és módszerválasztás](https://pte-mik.github.io/info/ux-ui-hu/content/02/02-01-research-questions-and-methods/)
- [Interjú és megfigyelés](https://pte-mik.github.io/info/ux-ui-hu/content/02/02-02-interviews-and-observation/)
- [Insightok, persona és user journey](https://pte-mik.github.io/info/ux-ui-hu/content/02/02-03-insights-personas-and-journeys/)
- [Figma – FigJam: affinity map és journey map](https://pte-mik.github.io/info/ux-ui-hu/content/02/02-04-figma-figjam-affinity-and-journey/)

### Használhatóság és akadálymentesség

Érthető, hibabíró és inkluzív felületek tervezése: a fő feladat akkor jó, ha eltérő helyzetben és képességekkel is végigvihető. A fejezet a használhatósági alapelveket (Nielsen heurisztikái), a WCAG szempontjait és a visszajelzések, hibák és állapotok szerepét kapcsolja össze, majd megmutatja, mikor válik a felhasználó terelése manipulációvá. A gyakorlati lecke megmutatja, hogyan készíthető egy rövid, annotált használhatósági és akadálymentességi audit.

- [Használhatósági alapelvek](https://pte-mik.github.io/info/ux-ui-hu/content/03/03-01-usability-principles/)
- [Inkluzív tervezés és WCAG](https://pte-mik.github.io/info/ux-ui-hu/content/03/03-02-inclusive-design-and-wcag/)
- [Hibák, visszajelzés és állapotok](https://pte-mik.github.io/info/ux-ui-hu/content/03/03-03-feedback-errors-and-states/)
- [Megtévesztő minták és tervezési etika](https://pte-mik.github.io/info/ux-ui-hu/content/03/03-04-deceptive-patterns-and-ethics/)
- [Figma – Annotált használhatósági audit](https://pte-mik.github.io/info/ux-ui-hu/content/03/03-05-figma-accessibility-audit/)

### Projektindítás és problémafeltárás

A féléves projekt hatókörének rögzítése: mi a megoldandó feladat, kiket érint, és miből lesz látható a siker. A fejezet a projektbrief, az érintettek, a célfelhasználó és a user story kapcsolatát tárgyalja, majd a kutatás eredményét problémaállítássá, „How Might We” kérdésekké és priorizált megoldási irányokká alakítja. A gyakorlati lecke a FigJam-ben elkészíti a prioritási mátrixot.

- [Projektbrief és érintettek](https://pte-mik.github.io/info/ux-ui-hu/content/04/04-01-brief-and-stakeholders/)
- [Célfelhasználó, igény és user story](https://pte-mik.github.io/info/ux-ui-hu/content/04/04-02-target-user-needs-and-user-stories/)
- [Problémaállítás, ötletelés és priorizálás](https://pte-mik.github.io/info/ux-ui-hu/content/04/04-03-problem-statement-hmw-and-prioritization/)
- [Figma – FigJam: HMW-kérdések és prioritási mátrix](https://pte-mik.github.io/info/ux-ui-hu/content/04/04-04-figma-figjam-hmw-and-matrix/)

### Információarchitektúra és feladatfolyamok

A tartalom és a navigáció szervezése abból indul ki, ahogyan a felhasználó gondolkodik és dönt. A fejezet a tartalom, a címkézés, a kártyarendezés és a sitemap, majd a navigáció és a keresés, végül a feladatfolyamok és a kivételes állapotok összefüggéseit tárgyalja. A gyakorlati lecke FigJamben megrajzolja a sitemapet és a fő user flow-t.

- [Tartalom, címkézés és sitemap](https://pte-mik.github.io/info/ux-ui-hu/content/05/05-01-content-labels-and-sitemap/)
- [Navigáció és keresés](https://pte-mik.github.io/info/ux-ui-hu/content/05/05-02-navigation-and-search/)
- [User flow és kivételes állapotok](https://pte-mik.github.io/info/ux-ui-hu/content/05/05-03-user-flows-and-edge-cases/)
- [Figma – FigJam: sitemap, kártyarendezés és user flow](https://pte-mik.github.io/info/ux-ui-hu/content/05/05-04-figma-figjam-sitemap-and-flow/)

### Wireframe és vizuális hierarchia

Gyors, olcsó képernyővázlatokkal tesszük vitathatóvá a szerkezetet, mielőtt a látvány részletei elterelnék a figyelmet. A fejezet bemutatja, hogyan lesz a user flow-ból wireframe, hogyan irányítja a figyelmet a hierarchia, az elrendezés és a szöveg, hogyan lesz a színekből, a betűkből és a rácsból következetes vizuális rendszer, és hogyan viselkednek a komponensek és a reszponzív nézetek. A gyakorlati lecke a Figma felületét és az Auto Layoutot tanítja a wireframe építéséhez.

- [Low-fi gondolkodás és képernyővázlat](https://pte-mik.github.io/info/ux-ui-hu/content/06/06-01-low-fi-and-screen-sketches/)
- [Hierarchia, elrendezés és szöveg](https://pte-mik.github.io/info/ux-ui-hu/content/06/06-02-hierarchy-layout-and-copy/)
- [Szín, tipográfia és rács](https://pte-mik.github.io/info/ux-ui-hu/content/06/06-03-color-typography-and-grid/)
- [Komponensek és reszponzív állapotok](https://pte-mik.github.io/info/ux-ui-hu/content/06/06-04-components-and-responsive-states/)
- [Figma – Felület, frame-ek, wireframe és Auto Layout](https://pte-mik.github.io/info/ux-ui-hu/content/06/06-05-figma-interface-wireframe-auto-layout/)

### Interakció és prototípus

A prototípus a feladatfolyam próbálható modellje, nem a kész termék utánzata. A fejezet az interakciós mintákat és az affordanciát, a prototípushűséget és a forgatókönyveket, valamint a mikrointerakciókat és az átmeneteket kapcsolja össze. A gyakorlati lecke a wireframe-eket kattintható Figma-prototípussá alakítja.

- [Interakciós minták, affordanciák és jelzők](https://pte-mik.github.io/info/ux-ui-hu/content/07/07-01-interaction-patterns-and-affordances/)
- [Prototípushűség és forgatókönyv](https://pte-mik.github.io/info/ux-ui-hu/content/07/07-02-fidelity-and-scenarios/)
- [Mikrointerakciók és átmenetek](https://pte-mik.github.io/info/ux-ui-hu/content/07/07-03-microinteractions-and-transitions/)
- [Figma – Prototípus és interakciók](https://pte-mik.github.io/info/ux-ui-hu/content/07/07-04-figma-prototyping/)

### Használhatósági tesztelés

Kis számú, jól vezetett tesztből is tanulhatunk, ha megfigyelést gyűjtünk a feladatvégzésről, nem ízléskérdéseket szavaztatunk meg. A fejezet a tesztcélok, a résztvevők, az etika, a feladatok, a moderálás, a mérőszámok és az eredmények súlyosság szerinti priorizálásának szempontjait tárgyalja. A Figma-gyakorlat a tesztelés mellett, párhuzamosan halad: a finomított felületek következetes vizuális nyelvét, a változókra és szövegstílusokra épülő mini UI-irányelvet építi fel.

- [Tesztcél, résztvevő és etika](https://pte-mik.github.io/info/ux-ui-hu/content/08/08-01-goals-participants-and-ethics/)
- [Feladatok, moderálás és mérőszámok](https://pte-mik.github.io/info/ux-ui-hu/content/08/08-02-tasks-moderation-and-metrics/)
- [Leletek, súlyosság és priorizálás](https://pte-mik.github.io/info/ux-ui-hu/content/08/08-03-findings-severity-and-prioritization/)
- [Figma – Változók, stílusok és mini UI-irányelv](https://pte-mik.github.io/info/ux-ui-hu/content/08/08-04-figma-styles-and-ui-guideline/)

### Iteráció és validáció

A teszt eredménye nem hibajegyzék: bizonyíték, amely alapján hipotéziseket, kompromisszumokat és javításokat kezelünk. A fejezet a hipotézisek és a döntési napló, a javítási ciklusok és kompromisszumok, az eredmények és a következő lépések kapcsolatát, végül azt, hogyan kerül a terv a fejlesztőcsapathoz. A gyakorlati lecke az ismétlődő felületi elemeket komponensekké, variánsokká és mini design systemmé rendezi Figmában.

- [Hipotézisek és döntési napló](https://pte-mik.github.io/info/ux-ui-hu/content/09/09-01-hypotheses-and-decision-log/)
- [Javítási ciklus és kompromisszumok](https://pte-mik.github.io/info/ux-ui-hu/content/09/09-02-improvement-cycles-and-tradeoffs/)
- [Eredmények és következő lépés](https://pte-mik.github.io/info/ux-ui-hu/content/09/09-03-results-and-next-steps/)
- [Átadás a fejlesztésnek](https://pte-mik.github.io/info/ux-ui-hu/content/09/09-04-design-handoff/)
- [Figma – Komponensek, variánsok és mini design system](https://pte-mik.github.io/info/ux-ui-hu/content/09/09-05-figma-components-and-design-system/)

### Projektprezentáció és portfólió

A jó bemutató nem a képernyők felsorolása, hanem egy ellenőrizhető design story: helyzet, bizonyíték, döntés, eredmény és tanulság. A fejezet a bizonyítékok, a bemutató szerkezete és vizuális narratívája, a portfólióeset és a reflexió szerepét mutatja be a projekt bemutatásában. A gyakorlati lecke megmutatja, hogyan állítható össze és adható elő a prezentáció Figmában vagy FigJamben.

- [Design story és bizonyíték](https://pte-mik.github.io/info/ux-ui-hu/content/10/10-01-design-story-and-evidence/)
- [Bemutató szerkezete és vizuális narratíva](https://pte-mik.github.io/info/ux-ui-hu/content/10/10-02-presentation-structure-and-visual-narrative/)
- [Portfólióeset és reflektív lezárás](https://pte-mik.github.io/info/ux-ui-hu/content/10/10-03-portfolio-case-and-reflection/)
- [Figma – A projekt bemutatása](https://pte-mik.github.io/info/ux-ui-hu/content/10/10-04-figma-presenting-your-project/)

---

## Kurzus-erőforrások

### Kurzus Repository

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/resources/class-work/

Ez a dokumentum összefoglalja a félév során használandó szoftvereket, technológiákat, valamint a beadandók, házi feladatok és az egyéni projekt technikai kereteit. A kurzus során a feladatok elkészítése és menedzselése egy egységes GitHub repository-ban történik.

##### Szükséges eszközök és ismeretek

A félév sikeres teljesítéséhez elengedhetetlen az alábbi eszközök magabiztos használata. Javasoljuk, hogy minél előbb szánj időt ezek megismerésére:

- Tanuld meg, hogyan kell a **[GitHub](https://docs.github.com/en/get-started/using-github/hello-world)**-ot használni!
- Töltsd le és telepítsd az **[Obsidian](https://obsidian.md/)** nevű szoftvert, és ismerkedj meg vele!
- Sajátítsd el a **[MarkDown](https://www.markdownguide.org/)** dokumentumok írásának rejtelmeit!
- Tanuld meg a **[PowerMD](https://pwmd.atom-forge.eu/)** használatát a Markdown alapú prezentációkhoz!
- Ismerkedj meg a **[Mermaid](https://mermaid.js.org/)** diagramok készítésével!
- A kurzusprojekt menedzseléséhez a [**GitHub Projects**](https://docs.github.com/en/issues/planning-and-tracking-with-projects/learning-about-projects/about-projects) (Kanban táblák) működését is érdemes tanulmányoznod!

##### A kurzus GitHub Repository felépítése

Hozz létre egy GitHub repót a tárgynak, és az alábbiak szerint használd a félév során. A repository egy helyen teszi követhetővé a házi feladatokat, az egyéni projektet és a prezentációkat. Az oktató innen találja meg az ellenőrizhető eredményeket és a beadott verziókat, te pedig később is visszakeresheted, hogyan haladt a munkád.

*A repository láthatóságát és az oktatói hozzáférést a kurzus beadási szabályai szerint állítsd be.*

###### Mappaszerkezet

- /
  - README.md
  - homework/
    - 01/
      - README.md
  - presentation/
    - 01-01/
      - README.md
      - presentation.md
      - handout.md
  - project/
    - README.md
    - docs/

------------------------------------------------------------------------

##### 1. Gyökér (Root) mappa

A projekt főkönyvtárában elhelyezett `README.md` fájl azonosít téged (Név, Neptun).

**Sablon: `/README.md` (részlet)**

``` markdown
---
name:
neptun:
---
Ez a repository egy helyen teszi követhetővé a házi feladatokat, az egyéni projektet és a prezentációkat. Az oktató innen találja meg az ellenőrizhető eredményeket és a beadott verziókat...
```

------------------------------------------------------------------------

##### 2. Homework (Házi feladatok)

- Ha kapsz házi feladatot, annak lesz egy sorszáma (általában az oktatási hét száma).
- Hozz létre a `homework` mappába egy ennek a számnak megfelelő mappát, pl. `01` (bevezető **0**-val, ha csak 1 számjegyű).
- Legyen benne egy `README.md` fájl, illetve ide kerülhetnek a további megoldást tartalmazó fájlok is.

**Sablon: `homework/01/README.md`**

``` markdown
---
week:
neptun:
---
{{Röviden: mit készítettél el ezen a héten?}}

{{Írd le a megoldás lényegét, és hivatkozz az ellenőrizhető fájlokra vagy külső eredményre. A linkek a repositoryn belül relatívak legyenek.}}
```

------------------------------------------------------------------------

##### 3. Presentation (Előadások)

- Az előadásaidat tedd a `presentation` mappába.
- Hozz létre minden előadásnak egy külön mappát a hét és a téma azonosítójából (pl. `presentation/01-01/`).

**Sablon: `presentation/01-01/README.md`**

``` markdown
---
week:
id:
---
# {{PREZENTÁCIÓ_CÍME}}

{{Egy-két mondatban hogy miről szól az előadás?}}
```

**Sablon: `presentation/01-01/presentation.md` (PowerMD fájl)**

``` markdown
<!--@slide Nyitás-->
# {{PREZENTÁCIÓ_CÍME}}

{{Rövid nyitó kérdés vagy probléma.}}

---

<!--@slide A téma lényege-->
# {{ELSŐ_FŐ_GONDOLAT}}

- {{KULCSSZÓ_VAGY_RÖVID_ÁLLÍTÁS}}
- {{KULCSSZÓ_VAGY_RÖVID_ÁLLÍTÁS}}

<!-- Ha folyamatot vagy kapcsolatot mutatsz be, a felsorolás helyett használhatsz ```mermaid nyelvű kódblokkot. -->

---

<!--@slide Tanulság-->
# {{LEGFONTOSABB_TANULSÁG}}

{{Egy rövid záró mondat.}}

<!-- A kész fájl PWMD-prezentáció. Töltsd ki a mezőket, szükség szerint ismételd a középső diát, és távolítsd el a szerkesztői megjegyzéseket. A `---` önálló sorban új diát kezd. YAML frontmattert ne használj, mert a PWMD nem támogatja. Szintaxis: https://pwmd.atom-forge.eu/syntax.md -->
```

**Sablon: `presentation/01-01/handout.md` (Opcionális)**

``` markdown
# {{PREZENTÁCIÓ_CÍME}}

<!-- Csak akkor készíts handoutot, ha a kurzus kiírása kéri. Önállóan olvasható magyarázat legyen, nem a diák másolata. -->

**Előadó:** {{HALLGATÓ_NEVE}}  
**Hét és téma:** {{HÉT_ÉS_TÉMA}}  
**Prezentáció:** [PWMD-forrás](presentation.md)

## Rövid összefoglaló

{{Miről szól a téma, és miért hasznos?}}

## A lényeg magyarázata

{{Teljes mondatokban magyarázd el a fő fogalmakat, összefüggéseket és egy releváns példát.}}

## Fő tanulságok

{{Mit érdemes megjegyezni?}}

## Megismert fogalmak

- **{{FOGALOM}}:** {{Pontos, önállóan érthető meghatározás.}}
```

------------------------------------------------------------------------

##### 4. Project (Egyéni Projekt)

- A projekt fájljait a `project/` mappában tartsd a választott technológiának megfelelő szerkezetben.
- Készíts egy `README.md`-t a rövid leírással, az eredményekkel és a heti timeline-nal.
- További dokumentumok (ha vannak) a `project/docs/` alá kerüljenek.

**Sablon: `project/README.md`**

``` markdown
# {{PROJEKT_CÍME}}

{{Rövid leírás: milyen problémát old meg a projekt, kinek készül, és mi a jelenlegi állapota?}}
## Timeline

| Hét | Cél / mérföldkő | Ellenőrizhető eredmény |
| --- | --------------- | ---------------------- |
| 01  | {{HETI_CÉL}}    | {{RÉSZEREDMÉNY}}       |
<!-- A táblázatot minden releváns hétre bővítsd. A konkrét feladatok aktuális állapotát a GitHub Projects Kanban-táblán kövesd, ne egy második kézi státuszlistában. -->
## GitHub Projects
- [PROJECT]({{GITHUB_PROJECT_URL}})
- A tábla a konkrét feladatok **Todo → In progress → Done** állapotát mutatja, és az oktató számára is elérhető.
## További dokumentumok
- Ha a kurzus vagy a projekt külön dokumentumot igényel, azt a `project/docs/` mappában tartsd, és itt linkeld.
- A kész repositoryban csak a ténylegesen szükséges dokumentumok és linkek maradjanak.
```

### Számonkérési és értékelési rendszer

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/resources/assessment/

A félév végi érdemjegy megszerzésének alapvető feltétele az órai jelenlét, egy kötelező beadandó feladat sikeres teljesítése, valamint a félév végi zárthelyi dolgozat (ZH) megírása.

###### 1. Jelenléti követelmények

A kontaktórák legalább 70%-án kötelező a részvétel. A félév során meghirdetett konzultációs órákon való részvétel ajánlott, de nem kötelező.

###### 2. Beadandó feladat

A félév során egy egyéni feladatot kötelező elkészíteni és beadni.

- **Értékelése:** Elfogadott / Elutasított.
- **Beadási határidő:** A szorgalmi időszak 12. hetének első munkanapja, 12:00 óra.
- **Pótleadási határidő:** A szorgalmi időszak utolsó hetének első munkanapja, 12:00 óra.

**Figyelem:** Amennyiben a hallgató a beadandó feladatot a pótleadási határidőig nem adja le, vagy annak értékelése „elutasított”, a tantárgy teljesítése automatikusan sikertelen (elégtelen).

###### 3. Zárthelyi dolgozat (ZH)

A szorgalmi időszak végén egy zárthelyi dolgozat megírása kötelező.

- **A ZH időpontja:** A szorgalmi időszak utolsó előtti hete.
- **Pót-ZH időpontja:** A szorgalmi időszak utolsó hete.

**Hiányzás és pótlás:** Amennyiben a hallgató sem a normál ZH-n, sem a pót-ZH-n nem tud megjelenni, egy harmadik pótlási időpontra kizárólag abban az esetben kaphat lehetőséget, ha **mindkét időpontra (a normál és a pót-ZH-ra is) kiterjedő orvosi igazolást** mutat be.

A tantárgy teljesítése automatikusan sikertelen (elégtelen), ha a hallgató a dolgozatot (vagy jogosultság esetén a pót-ZH-t) nem írja meg, vagy annak eredménye elégtelen (1).

###### 4. Az érdemjegy megállapítása és a vizsga

Az érdemjegy megállapítása legalább elégséges (2) ZH és elfogadott beadandó esetén a következőképpen történik:

- **Megajánlott jegy:** Alapesetben, amennyiben a zárthelyi dolgozat eredménye jó (4) vagy jeles (5), a hallgató ezt a jegyet kaphatja megajánlott félév végi érdemjegyként. **Fontos kiemelni, hogy a megajánlott jegy megadása minden esetben oktatói döntéskörbe tartozik.** A döntés során az oktató a ZH eredményén felül figyelembe veszi a beadandó feladat minőségét, valamint a hallgató egész féléves órai aktivitását is.
- **Szóbeli vizsga:** Amennyiben a zárthelyi dolgozat eredménye elégséges (2) vagy közepes (3) – illetve ha a hallgató nem kap megajánlott jegyet –, a vizsgaidőszakban szóbeli vizsgát kell tennie. A szóbeli vizsga nem előre kiadott tételsor alapján történik: a teljes féléves tananyag átfogó ismeretét kéri számon, emellett a hallgatónak meg kell védenie a saját beadandó feladatát is.

###### 5. Értékelési skála (ZH és vizsga esetén egyaránt)

A százalékos teljesítmények érdemjegyre történő átszámítása az alábbi ponthatárok alapján történik:

|  **1**   |   **2**   |   **3**   |   **4**   |   **5**    |
|:--------:|:---------:|:---------:|:---------:|:----------:|
| 0% – 40% | 41% – 55% | 56% – 70% | 71% – 85% | 86% – 100% |

---

## 1. fejezet — UX, UI és termékgondolkodás

### UX, UI és termékgondolkodás

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/01/01-00-overview/

Ebben a fejezetben tisztázzuk, mi az élmény, mi a felület, és miért nem ugyanaz a kettő. Megnézzük, hogyan ütközik a felhasználó, a szervezet és a technikai környezet célja, majd megtanulunk egy hétköznapi digitális helyzetből tervezhető, mérhető problémát fogalmazni. A fejezet végén egy FigJam-boardon rögzíted a saját projektötleted kiindulópontját.

- [UX, UI és szolgáltatásélmény](https://pte-mik.github.io/info/ux-ui-hu/content/01/01-01-ux-ui-and-service-experience/)
- [Felhasználói cél, szervezeti cél és korlát](https://pte-mik.github.io/info/ux-ui-hu/content/01/01-02-goals-and-constraints/)
- [Problémakeretezés és sikerkritérium](https://pte-mik.github.io/info/ux-ui-hu/content/01/01-03-problem-framing-and-success/)
- [Figma – FigJam alapok](https://pte-mik.github.io/info/ux-ui-hu/content/01/01-04-figma-figjam/)

### UX, UI és szolgáltatásélmény

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/01/01-01-ux-ui-and-service-experience/

##### Célok

A lecke végére meg tudod különböztetni a felület vizuális minőségét a teljes felhasználói élménytől. Meg tudod nevezni egy digitális szolgáltatás érintkezési pontjait, egy problémát felhasználói feladat és következmény összefüggéseként tudsz leírni, és látod, milyen szakaszokból áll a tervezési folyamat, amelyet a félév során végigjársz.

##### Miért kezdjük itt?

Aki először hall az UX/UI tervezésről, gyakran a „szép appokra” gondol: lekerekített gombokra, ügyes színekre, finom animációkra. Ez érthető, hiszen ezt látjuk. A tervezés nagyobbik része viszont nem látszik: annak megértése, hogy ki mit szeretne elérni, hol akad el, mit ért félre, és mi történik, ha valami nem sikerül. Ha ezt az alapot kihagyjuk, a legszebb felület is csak szép dobozba csomagolt bizonytalanság marad.

Az első lecke ezért két dolgot tisztáz. Az egyik, hogy pontosan mit tervezünk, amikor „élményt” tervezünk. A másik, hogy milyen lépésekben jutunk el a homályos ötlettől a kipróbált megoldásig. A tananyag fejezetei ezt a folyamatot követik.

##### Mit jelent az UX?

> **Megjegyzés**
>
> Kulcsgondolat

> **Megjegyzés**
>
> Az **UX**, vagyis user experience (felhasználói élmény) nem egy alkalmazás „hangulata”, és nem egy külön képernyő terve. Az élmény akkor kezdődik, amikor valaki felismeri a saját célját, és akkor ér véget, amikor tudja, hogy elérte-e azt, illetve viseli a következményét.
>
> Vegyünk egy hétköznapi példát: valaki időpontot foglal az okmányirodába, mert lejár a személyi igazolványa. Az élménye nem az „Időpont foglalása” gombra kattintásnál kezdődik. Már akkor elkezdődik, amikor megpróbálja kideríteni, mit kell magával vinnie, és hol tud időpontot foglalni. Része az, hogy érti-e a feltételeket, hogy hibátlanul ki tudja-e tölteni az űrlapot, hogy kap-e visszaigazolást, és hogy két héttel később vissza tudja-e keresni, melyik időpontra foglalt. Ha a folyamat bármelyik pontján bizonytalan, az az élmény része, akkor is, ha az adott képernyő önmagában jól néz ki.
>
> Az UX tehát **folyamat és következmény**, nem pillanatnyi benyomás. Három kérdés segít észben tartani:
>
> 1.  Mit akar elérni az ember? (cél)
> 2.  Mi történik útközben? (lépések, döntések, akadályok)
> 3.  Mi lesz a végén: mit tud, mit érez, mi vár rá? (következmény)
>
> ## Mit jelent az UI?
>
> Az **UI**, vagyis user interface (felhasználói felület) az a réteg, amelyen keresztül a felhasználó a folyamatot látja és kezeli: címsorok, gombok, mezők, navigáció, ikonok, színek, térközök és visszajelzések. Az UI fontos, mert rajta keresztül válik érthetővé a rendszer. Ha a gombok nem látszanak gombnak, vagy a hibaüzenet olvashatatlan, akkor a legjobb folyamat sem fog működni.
>
> Az UI és az UX viszonyát jól mutatja egy hasonlat. Az UI olyan, mint egy étterem berendezése, tányérjai és étlapja. Az UX az egész vacsora: a foglalás, az érkezés, a várakozás, az ételek sorrendje, a számla, és az, hogy a vendég jól érezte-e magát. Szép tányérokkal is lehet rossz vacsorát felszolgálni, és egyszerű berendezésben is lehet kiváló estét tölteni.
>
> Gyakorlati következmény: a „tegyük modernebbé” önmagában **nem tervezési cél**. A kérdés inkább az, hogy **melyik ember milyen helyzetben milyen feladatot nem tud most elég biztosan, gyorsan vagy méltányosan elvégezni?** A felület ennek a megoldásához ad eszközöket.
>
> ## Egy folyamatot tervezünk, nem egy képernyőt
>
> A **feladatfolyam** a cél eléréséhez szükséges lépések, döntések és állapotok sora. Nézzük meg egy online vonatjegy-vásárláson. A jegyvásárló alkalmazás kezdőképernyőjén lehet egy nagy, látványos útvonalkereső. A valódi élmény azonban több lépésből áll:
>
> 1.  Az utas eldönti, hogy vonattal megy, és mikor szeretne odaérni.
> 2.  Keres egy járatot, amely időben, átszállásban és árban megfelel neki.
> 3.  Összehasonlít néhány lehetőséget: indulás, menetidő, átszállás, kedvezmény, helyjegy.
> 4.  Kiválaszt egyet, és fizet.
> 5.  Az utazás napján megtalálja a jegyet, felmutatja a kalauznak, és ha késik a vonat, tudja, mire jogosult.
>
> Ha csak a harmadik lépés képernyőjét tervezzük meg, könnyen elvesznek az előzmények és a következmények. A „Legolcsóbb” címke kevés, ha nem derül ki, hogy a jegy csak egy adott járatra érvényes, és késés esetén nem használható a következő vonaton. A jó UX nem azt jelenti, hogy minden egyszerre látható; azt jelenti, hogy a döntés pillanatában a szükséges információ elérhető és érthető.
>
> ```
> flowchart LR
>     A["Cél:<br>időben odaérni"] --> B["Járat keresése"]
>     B --> C["Összehasonlítás"]
>     C --> D["Választás és fizetés"]
>     D --> E["Jegy a telefonon"]
>     E --> F["Utazás:<br>ellenőrzés, késés"]
>     C -.->|"nincs megfelelő"| B
> ```
>
> Az ábrán a szaggatott nyíl azt mutatja, hogy a felhasználó útja ritkán lineáris: visszalép, újra keres, meggondolja magát. A jó tervezés ezt is figyelembe veszi.
>
> ## Érintkezési pontok és szolgáltatásélmény
>
> A **szolgáltatásélmény** a digitális felületen túlmutató, teljes ügyfélút élménye. Az **érintkezési pont** a szolgáltatás bármely pillanata vagy csatornája, ahol a felhasználó információval, felülettel vagy szervezettel találkozik.
>
> A vonatjegynél ezek: az alkalmazás képernyői, a fizetési visszaigazoló e-mail, a jegy QR-kódja, a pályaudvari kijelző, a kalauz, aki a jegyet ellenőrzi, a késésről szóló értesítés és a visszatérítési űrlap. A felhasználó nem érzékeli, hogy ezeket más-más csapat vagy rendszer működteti. Ha az alkalmazás azt mondja, hogy a jegy érvényes, de a kalauz készüléke nem tudja beolvasni, az utas számára a szolgáltatás hibázott, nem „a QR-kód-olvasó alrendszer”. Az ő szemszögéből egyetlen szolgáltatás van, nem tíz érintkezési pont.
>
> Ez nem azt jelenti, hogy egy hallgatói projektben minden csatornát teljes részletességgel meg kell tervezni. Azt jelenti, hogy azonosítanod kell a **kritikus pontokat**: azokat, ahol egy hiba vagy bizonytalanság miatt a felhasználó feladja a feladatot, vagy rossz döntést hoz. Egy feladat akkor tekinthető lezártnak, ha a felhasználó azt is tudja, mi történt, mi fog ezután történni, és hol kérhet segítséget.
>
> ## UX, UI és product design
>
> A **terméktervezés (product design)** kifejezés általában a problémamegértést, a megoldás kialakítását és a termékcélokkal való összehangolását fogja össze. Nem minden szervezet használja ugyanígy a szerepneveket. Van, ahol az „UX designer” kutat és wireframe-et rajzol, máshol az „UI designer” csinálja a vizuális stílust, és megint máshol egyetlen „product designer” viszi végig az egészet. Mellettük gyakran dolgozik UX-kutató, UX-író (a felület szövegeiért felel) és a fejlesztőcsapat.
>
> A lényeg állandó: a design döntés nem csak ízlés. Kutatásra, működési korlátra, üzleti célra, technológiára és a felhasználóra vonatkozó bizonyítékot mérlegel. Egy bejelentkezési folyamatban például a szervezet csökkenteni szeretné a visszaélést, a fejlesztő biztonságos azonosítást akar, a felhasználó pedig gyorsan be szeretne lépni. A jó terv nem választja ki egyszerűen az egyik célt a többi helyett. Megvizsgálja, mekkora a hiba kockázata, milyen lépés indokolt, és hogyan lehet a szükséges biztonságot érthetően kommunikálni.
>
> ## A tervezési folyamat: a kettős gyémánt
>
> Hogyan jutunk el egy homályos ötlettől egy kipróbált megoldásig? Az egyik legismertebb modell a brit Design Council **kettős gyémántja** (Double Diamond). Négy szakaszból áll, és két „gyémántot” rajzol: mindkettőben előbb kitágítjuk a lehetőségeket, majd leszűkítjük őket.
>
> ```
> flowchart LR
>     A["Feltárás<br>(kutatás)"] --> B["Meghatározás<br>(a probléma)"]
>     B --> C["Kidolgozás<br>(ötletek, prototípus)"]
>     C --> D["Megvalósítás<br>(teszt, átadás)"]
>     D -.->|"új kérdés"| A
> ```
>
> - **Feltárás (discover):** megértjük a helyzetet, mielőtt bármit eldöntenénk. Ide tartozik a felhasználói kutatás (2. fejezet) és a meglévő megoldások értékelése (3. fejezet).
> - **Meghatározás (define):** a sok megfigyelésből egyetlen, világos problémát választunk (4. fejezet).
> - **Kidolgozás (develop):** sok megoldásirányt keresünk, és megépítjük a legígéretesebbeket: információarchitektúra, wireframe, prototípus (5–7. fejezet).
> - **Megvalósítás (deliver):** kipróbáljuk, javítjuk és átadjuk a megoldást (8–10. fejezet).
>
> Az első gyémánt arról szól, hogy **a jó problémát** oldjuk meg, a második arról, hogy **jól** oldjuk meg. A modell nem lineáris recept: a teszt gyakran visszaküld a kutatáshoz, ahogy az ábra szaggatott nyila mutatja. A félév fejezetei ezt a sorrendet követik, ezért kerül például a projektbrief a kutatás után. A brief már a kutatásból tanultakra épül.
>
> ## Példa: a kerékpárkölcsönző „modern appja”
>
> Egy városi közösségi kerékpárkölcsönző üzemeltetője ezzel a kéréssel érkezik: „Kell egy modern, térképes app.” Ebben a mondatban egyetlen szó sem a felhasználóról szól. Mielőtt bármit rajzolnánk, érdemes feltenni a kérdést: **mit nem tud most a felhasználó elég biztosan, gyorsan vagy méltányosan elvégezni?**
>
> Az ügyfélszolgálati panaszok egy része kiderül, hogy nem a kerékpár megtalálásáról szól, hanem a bérlés végéről. Az utasok leteszik a kerékpárt a dokkolóba, de nem biztosak benne, hogy a rendszer rögzítette a visszaadást, ezért a percdíj tovább fut, vagy fölöslegesen telefonálnak. Ha ez igaz, akkor a „modernebb térkép” nem oldja meg a problémát. Egy egyértelmű visszaadási visszaigazolás (a dokkolón, az alkalmazásban és értesítésben is) viszont igen. Ez egyben érintkezési pont-probléma is: a dokkoló fénye, az alkalmazás és az e-mail háromféle jelzést ad, és ha ezek ellentmondanak, az utas nem tudja, melyiknek higgyen.
>
> Hogy ez a feltevés igaz-e, és hányan járnak így, azt kutatással kell megállapítani (2. fejezet). A példa azt mutatja meg, hogy a megrendelő által megnevezett megoldás és a felhasználó valódi problémája gyakran nem ugyanaz.
>
> ## Gyakori tévhitek
>
> | Állítás | Pontosítás |
> |----|----|
> | „Az UX a kutatás, az UI a rajzolás.” | A kutatás fontos UX-tevékenység, de a prototípus, a szöveg, a hibaállapot és a tesztelés is az élményt alakítja. Az UI-tervezőnek is értenie kell a felhasználói feladatot. |
> | „Ha a felhasználó végül eléri a célt, a folyamat jó.” | Nem feltétlenül. Lehet, hogy túl sok bizonytalansággal, kerülővel vagy olyan hibakockázattal jutott el oda, amely legközelebb elriasztja. |
> | „A felhasználó mindig tudja, mire van szüksége.” | A saját helyzetét és nehézségét jól ismeri, de a megfelelő megoldási forma megtervezése a kutatás és az iteráció feladata. |
> | „A tervezési folyamat egyirányú.” | A kettős gyémánt szakaszai között gyakran visszalépünk; a teszt új kutatási kérdést vethet fel. |
>
> ## Röviden
>
> - Az UX a teljes élmény a céltól a következményig; az UI az a réteg, amelyen keresztül a felhasználó a folyamatot látja és kezeli.
> - Folyamatot tervezünk, nem képernyőt; az érintkezési pontok a felületen kívül is léteznek, és a felhasználó egyetlen szolgáltatásnak érzékeli őket.
> - A kettős gyémánt négy szakasza (feltárás, meghatározás, kidolgozás, megvalósítás) a félév fejezeteinek sorrendjét is adja.
>
> ## Ellenőrző kérdések
>
> 1.  Mi a különbség UX és UI között egy konkrét digitális szolgáltatásban, amelyet te is használsz?
> 2.  Nevezz meg három érintkezési pontot, amely nem maga a fő alkalmazásképernyő, és mondd meg, hol okozhat bizonytalanságot közülük valamelyik.
> 3.  Miért nem elég egy problémát úgy megfogalmazni, hogy „a felület elavult”?
> 4.  Miért van két „gyémánt” a kettős gyémánt modellben, és mi történne, ha az elsőt kihagynánk?
>
> 
>
> Jegyzetek
>
> 
>
> **Források**
>
> - A kettős gyémánt modell a brit Design Council-tól származik: [The Double Diamond (Design Council)](https://www.designcouncil.org.uk/our-resources/the-double-diamond/), angolul.
>
> **Egyszerűsítések és korlátok**
>
> - A szerepnevek (UX designer, UI designer, product designer) szervezetenként eltérnek; a lecke a tipikus felosztást mutatja.
> - A kerékpárkölcsönző és a vonatjegy példája kitalált, a módszer bemutatására szolgál.
>
> 
>
>

### Felhasználói cél, szervezeti cél és korlát

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/01/01-02-goals-and-constraints/

##### Célok

A lecke végére különválasztod a felhasználó által elérni kívánt eredményt, a szolgáltató célját és a megoldás korlátait. Egy konfliktust úgy tudsz leírni, hogy látszódjon: ki mit nyer, ki milyen kockázatot visel, és melyik állítás bizonyított, illetve melyik csak feltételezett.

##### Miért kell több nézőpont?

Az előző leckében láttuk, hogy az élmény a felhasználó céljától a következményig tart. Egy digitális termék azonban sosem csak a felhasználóé. Valaki megrendelte, valaki üzemelteti, valaki fizeti, és valaki egy régi rendszer fölé építi. Ha ezekből csak a felhasználói nézőpontot látjuk, olyan megoldást tervezünk, amelyet senki nem tud kiszolgálni. Ha csak a szervezetét, olyat, amelyet senki nem akar használni.

A jó tervező ezért egyszerre három dolgot tart fejben: mit akar a felhasználó, mit akar a szervezet, és mi korlátozza a megoldást. A három nézőpont nem ellensége egymásnak, de nem is ugyanaz, és a tervezési döntések nagy része a köztük lévő feszültség kezeléséről szól.

##### Három nézőpont, egy döntés

> **Megjegyzés**
>
> Kulcsgondolat

> **Megjegyzés**
>
> A digitális termékekben ritkán létezik „mindenkinek jó” döntés. A webáruház vásárlója gyorsan és biztonságosan szeretne fizetni. A bolt szeretné, hogy visszatérjen, és hogy kevesebb legyen a visszaküldött áru. Az üzemeltetőnek pontos adatra, biztonságra és fenntartható folyamatra van szüksége. Ezek nem ellenségek, de nem is ugyanazok.
>
> ### A felhasználói cél
>
> A **felhasználói cél** nem felületi művelet, hanem a kívánt eredmény. A vásárló nem azt akarja, hogy rákattintson a „Kosárba” gombra; azt akarja, hogy **a megfelelő termék időben megérkezzen hozzá, és ne fizessen többet, mint amire számított**. A kattintás csak eszköz. A különbség azért fontos, mert ha a célt a műveletre szűkítjük, a megoldások köre is szűk marad. Ugyanazt a célt szolgálhatja egy pontos szállítási becslés, egy egyértelmű méretválasztó vagy egy egyszerű visszaküldés.
>
> Jó felhasználói cél tesztje: **meg lehet-e fogalmazni anélkül, hogy a felületre utalnánk?** „Regisztrálni az oldalon” nem felhasználói cél, mert a regisztráció egy lépés, amelyet a szervezet kér. „Megkapni a cipőt a hétvégi túra előtt” az.
>
> ### A szervezeti cél
>
> A **szervezeti cél** (más néven üzleti cél) a szolgáltató vagy a megrendelő számára kívánatos eredmény. Lehet bevétel, de lehet kevesebb ügyfélszolgálati hívás, magasabb elégedettség, kisebb csalási kockázat vagy jobb adatminőség. Fontos, hogy a szervezeti cél legitim: egy szolgáltatásnak működnie kell ahhoz, hogy a felhasználó egyáltalán elérje. A tervező feladata nem az, hogy a szervezeti célt „legyőzze”, hanem hogy lássa, hol találkozik vagy ütközik a felhasználóéval.
>
> A szervezeti célt gyakran egy **mérőszám** képviseli: konverziós arány (a látogatók hány százaléka vásárol), visszatérő vásárlók aránya, átlagos kosárérték. A mérőszám hasznos, de csak egy jele a célnak. Ha egy csapat a mérőszámot magát kezdi optimalizálni, könnyen olyan megoldást talál, amely a számot javítja, a felhasználó helyzetét pedig rontja.
>
> ### A korlát
>
> A **korlát** a megoldás mozgásterét behatároló tény. Lehet technikai (egy régi rendszer csak éjszakánként frissít), jogi (adatvédelem, fogyasztóvédelem), szervezeti (jóváhagyási folyamat), anyagi vagy időbeli. A korlát nem azonos a kifogással. A „technikai korlát” sokszor túl általános mondat, amelyet érdemes lebontani:
>
> - Melyik rendszer nem tud valamit?
> - Milyen adat hiányzik, és ki kezeli?
> - Meddig változtatható a folyamat, és ki dönthet róla?
> - Mi az a legkisebb kerülőút, amely a felhasználó számára még elfogadható?
>
> Egy szállásfoglaló oldal például lehet, hogy csak éjszakánként frissíti a partnerszállodák szabad szobáinak számát. Ebből nem az következik, hogy a vendégnek találgatnia kell. Lehet jelezni az adat frissességét („Utoljára tegnap 23:00-kor frissítve”), alternatív tájékoztatást adni, vagy a kritikus döntést megerősíteni. A korlát így a tervezési feladat része lesz, nem a vége.
>
> ## Miért veszélyes a célok összemosása?
>
> Ha egy csapat a saját mérőszámát nevezi felhasználói előnynek, könnyen manipulatív vagy csak rövid távon működő megoldást készít. Egy hírportál például a hírlevél-feliratkozások növelése érdekében minden cikk elején felugró ablakot jelenít meg. Ez rövid távon több e-mail-címet hozhat, de a cikk első olvasását megszakítja, különösen mobilon vagy képernyőolvasóval, és a látogató egy része inkább bezárja az oldalt. Az ilyen, a felhasználó döntését torzító megoldásokkal a 3. fejezetben, a megtévesztő mintáknál részletesen foglalkozunk.
>
> Ebből nem az következik, hogy minden szervezeti cél rossz. Inkább az, hogy a döntés hatását meg kell nevezni. Ha egy adat kötelező a szolgáltatás nyújtásához, mondd el, miért, mikor használják, és mi történik nélküle. A világos indoklás nem csak etikai kérdés: csökkenti a bizonytalanságot és a hibás adatbevitel esélyét is.
>
> ## A döntési táblázat
>
> A három nézőpont rendezéséhez használj háromoszlopos táblázatot. Az elsőben a felhasználói cél szerepel, a másodikban a szervezeti cél vagy működési igény, a harmadikban a korlát. Ezután minden sorhoz adj **bizonyítékcímkét**:
>
> - **kutatási adat:** valakitől hallottad, vagy megfigyelted;
> - **brief:** a megrendelő írta le;
> - **szakmai szabály:** jogszabály, szabvány, bevált gyakorlat;
> - **feltételezés:** logikusnak tűnik, de nem ellenőrizted.
>
> Ez azért hasznos, mert megakadályozza, hogy a feltételezés később tényként kerüljön a prezentációba. Egy kis sportbolt webáruházánál például:
>
> | Felhasználói cél | Szervezeti cél / igény | Korlát | Bizonyíték |
> |----|----|----|----|
> | A megfelelő méretű cipőt elsőre megrendelni | Kevesebb visszaküldés | A gyártók méretezése eltér, a bolt nem mér minden terméket | brief |
> | Gyorsan, fiók nélkül fizetni | Visszatérő vásárlók, hírlevél-feliratkozók | A számlázáshoz név és cím kell | szakmai szabály (számlázás) |
> | Tudni, mikor érkezik a csomag | Kevesebb „hol a csomagom?” hívás | A futárcég csak napi bontásban ad becslést | feltételezés |
>
> A „feltételezés” címkék kijelölik a következő fejezet, a felhasználói kutatás feladatát.
>
> ## Példa: kötelező regisztráció a pénztárnál
>
> A sportbolt vezetése azt szeretné, hogy mindenki regisztráljon fizetés előtt, mert így később személyre szabott ajánlatot küldhet, és könnyebben kezeli a visszaküldést. A szervezeti cél érthető. A vásárló azonban egyszer akar cipőt venni, és a pénztárnál felbukkanó kötelező regisztráció (jelszó kitalálása, e-mail-cím megerősítése) a feladat legérzékenyebb pontján tesz elé egy új, váratlan akadályt. A webáruházak használhatóságát vizsgáló kutatások visszatérően azt találják, hogy a kötelező fiók létrehozása az egyik gyakori oka a kosár elhagyásának.
>
> A döntési kérdés ezért nem az, hogy „kell-e regisztráció”, hanem hogy **melyik értékhez szükséges valóban azonosítás**. A vásárlás működhet vendégként; a szállításhoz és a számlához kért adatok úgyis megadódnak. A fiók létrehozását a sikeres vásárlás *után* lehet felajánlani („Mentsd el az adataidat a következő rendeléshez: csak egy jelszó kell”), amikor a vásárló már látja az értékét. A terv így a szervezeti igényt is támogatja, de nem teszi indokolatlanul nehézzé az elsődleges feladatot.
>
> A döntési táblázatban ezt egy új sor rögzíti: a „vendégként is lehet vásárolni” állítás most még feltételezés arról, hogy csökkenti az elhagyott kosarak számát, amit a bolt saját adataival később ellenőrizni kell.
>
> ## Gyakori tévhitek
>
> | Állítás | Pontosítás |
> |----|----|
> | „A több adat mindig jobb élményt ad.” | Csak akkor, ha az adat releváns, az előnye érthető, és a kérés arányos a helyzettel. |
> | „A korlát miatt nincs tervezési döntés.” | A korlát kijelöli a mozgásteret; a felhasználó felé közvetített állapot, magyarázat és kerülőút továbbra is tervezhető. |
> | „A szervezeti cél és a felhasználó érdeke mindig ellentétben áll.” | Sokszor ugyanaz a jó feladatbefejezés, például a pontos rendelés, szolgálja mindkettőt. A konfliktust azonosítani kell, nem feltételezni. |
> | „A felhasználói cél az, amit a felhasználó kér.” | A kért funkció gyakran megoldási javaslat. A cél mögötte van (erről a 4. fejezetben lesz szó). |
>
> ## Röviden
>
> - A felhasználói cél kívánt eredmény, nem felületi művelet; a szervezeti cél legitim, de nem azonos vele, és a mérőszám csak a jele.
> - A korlát a tervezési feladat része; bontsd le, ki, mit és meddig tud változtatni.
> - A bizonyítékcímkék (kutatási adat, brief, szakmai szabály, feltételezés) megvédenek attól, hogy a feltételezés ténnyé váljon.
>
> ## Ellenőrző kérdések
>
> 1.  Miért nem felhasználói cél a „regisztrálni az oldalon”, és milyen cél állhat mögötte?
> 2.  Milyen kérdésekkel bontható le egy homályos technikai korlát?
> 3.  Mondj példát olyan szervezeti mérőszámra, amelynek optimalizálása rontaná a felhasználó helyzetét.
> 4.  Melyik állítás a projektedben feltételezés, amelyet kutatással vagy egyeztetéssel kellene ellenőrizni?
>
> 
>
> Jegyzetek
>
> 
>
> **Források**
>
> - A vendégként való vásárlás és a kosárelhagyás összefüggését a Baymard Institute webáruház-használhatósági kutatásai rendszeresen vizsgálják: [Baymard Institute – Checkout Usability](https://baymard.com/research/checkout-usability), angolul. A pontos arányok évről évre változnak, ezért a lecke nem idéz számot.
>
> **Egyszerűsítések és korlátok**
>
> - A sportbolt és a hírportál példája kitalált.
>
> 
>
>

### Problémakeretezés és sikerkritérium

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/01/01-03-problem-framing-and-success/

##### Célok

A lecke végére megoldási ötlet helyett felhasználói problémát tudsz megfogalmazni, a problémát bizonyítékra épülő és ellenőrizendő állításokra tudod bontani, és olyan sikerkritériumot tudsz írni, amelyet prototípuson vagy teszten valóban ellenőrizni lehet.

##### Miért nem elég egy jó ötlet?

Majdnem minden tervezési munka egy ötlettel indul: „kell egy mobilapp”, „tegyünk be chatbotot”, „legyen egy modernebb dashboard”. Ezek a mondatok természetesek, de van bennük egy csapda: megoldást neveznek meg, mielőtt a probléma ismert lenne.

Ha túl korán ragaszkodunk egy megoldáshoz, a későbbi kutatás csak azt keresi majd, miért jó a már kiválasztott ötlet. Ezt hívják **megerősítési torzításnak** (confirmation bias): hajlamosak vagyunk észrevenni és előnyben részesíteni azokat az információkat, amelyek a meglévő véleményünket igazolják, és átsiklani azokon, amelyek ellentmondanak neki. A torzítás ellen nem az akaraterő véd, hanem a módszer: a megoldás helyett a **problémát** fogalmazzuk meg, mégpedig úgy, hogy ellenőrizhető legyen.

##### A megoldás nem probléma

> **Megjegyzés**
>
> Kulcsgondolat

> **Megjegyzés**
>
> A „kell egy mobilapp” javaslat egy lehetséges megoldásra. Nem mondja meg, ki a használó, mit próbál elérni, mi akadályozza, és mekkora a hiba következménye. A jó problémamegfogalmazás ezekre a kérdésekre válaszol, és csak utána jön a megoldás.
>
> Hasznos keret, amelyet a féléves projekt során végig használni fogsz:
>
> > **\[Felhasználó\] \[helyzetben\] \[célt\] szeretné elérni, de \[akadály\] miatt \[következmény\] éri.**
>
> Például: „A konferenciára először érkező látogató a programja összeállításakor össze szeretné hasonlítani az egymással párhuzamos előadásokat, de az időpontok több külön nézetben jelennek meg, ezért bizonytalan döntést hoz, és később módosítania kell a jelentkezését.” Ez még nem megoldás. Viszont kijelöli a vizsgálatot: tényleg ez okozza-e a gondot, kiknek, milyen gyakran, és milyen információ segítene.
>
> ## A probléma elemei
>
> A **problémakeretezés** a felhasználó, a helyzet, a cél, az akadály és a következmény világos megfogalmazása. Nézzük meg elemenként, miért kell mind az öt.
>
> - **Felhasználó:** nem „mindenki”, hanem akinek a helyzetét meg tudod figyelni. „Konferenciára először érkező látogató”, nem „a látogatók”.
> - **Helyzet:** ugyanaz az ember mást igényel, amikor először tájékozódik, és mást közvetlenül egy határidő előtt. A helyzet adja a feladat kontextusát: idő, eszköz, környezet, érzelmi állapot.
> - **Cél:** a kívánt eredmény, nem a felületi művelet (az előző lecke szerint).
> - **Akadály:** ami a célt nehezíti. Ez a tervezés tárgya; ide jönnek majd a tartalmi, szerkezeti és vizuális megoldások.
> - **Következmény:** ez mutatja meg a súlyt. Egy félreérthető címke bosszantó lehet, egy rosszul értett lemondási feltétel viszont pénzvesztést vagy elveszett időpontot okozhat. A következmény segít priorizálni.
>
> A probléma mérete is számít. „Az önkormányzati ügyintézés bonyolult” igaz lehet, de egy féléves projekt számára kezelhetetlen. A „lakos nem tudja megállapítani, kell-e még dokumentumot feltöltenie a kérelem elküldése előtt” már vizsgálható és tervezhető feladat. Ha a problémád túl nagy, szűkítsd addig, amíg egyetlen felhasználó egyetlen feladatát le tudod írni.
>
> ## Feltételezések és bizonyítékok
>
> Minden kezdeti problémakeret tartalmaz feltevést. Ez nem hiba, hiszen az elején még nem tudhatunk mindent. A hiba az, ha a feltevést tényként kezeljük. Ezért készíts **feltételezési térképet**: sorold fel a problémakeret állításait, mindegyikhez írd oda, honnan származik, és becsüld meg, mi változna, ha tévesnek bizonyulna.
>
> A konferenciás példánál:
>
> | Állítás | Forrás | Ha téves, mi változik? |
> |----|----|----|
> | Az új látogatók telefonon állítják össze a programjukat | feltételezés | Közepes: a mobilnézet akkor is kell, de nem az a fő kérdés |
> | Az ütközéseket csak a jelentkezés után veszik észre | feltételezés | Nagy: ha előtte is észreveszik, a probléma máshol van |
> | A szervezők sok utólagos módosítási kérést kapnak | brief | Közepes: más bizonyítékot kell keresni a súlyra |
>
> A harmadik oszlop kijelöli, mit kell előbb ellenőrizni. Az a feltételezés, amelynek tévedése a teljes tervet megváltoztatná, **kutatási prioritás**. A második sor ilyen: ha kiderül, hogy a látogatók előre látják az ütközést, csak nem tudnak választani, akkor egészen más tervezési feladat áll előttünk.
>
> A feltételezésekből később **tervezési hipotézis** lesz, vagyis ellenőrizhető állítás egy változtatás hatásáról; erről a 9. fejezetben tanulunk. Most elég, ha megkülönbözteted: a feltételezés még nem ellenőrzött állítás a *helyzetről*.
>
> ## Sikerkritérium: miből tudjuk, hogy jobb lett?
>
> A **sikerkritérium** megfigyelhető jel, amelyből eldönthető, elérte-e a felhasználó a célt. Miért kell előre kitalálni? Mert ha a teszt után döntünk arról, mi számít sikernek, akaratlanul is a kapott eredményhez igazítjuk. Ez ugyanaz a megerősítési torzítás, csak a folyamat végén. A sikerkritérium a kutatás „mérőrúdja”, és azért kell előre rögzíteni, hogy ne mozdíthassuk el.
>
> Jó sikerkritérium jellemzői:
>
> - **viselkedéshez vagy megértéshez kapcsolódik,** nem ízléshez („legyen letisztult”, „szeressék”);
> - **egyértelműen leírja a feladatot és a siker jelét;**
> - lehetőség szerint **a hibát vagy a ráfordítást is** megnevezi, például: külső segítség nélkül, két percen belül.
>
> | Gyenge | Jobb |
> |----|----|
> | „A felület legyen áttekinthető.” | „A résztvevő külső segítség nélkül kiválaszt két, egymással nem ütköző előadást, és meg tudja mondani, miért nem ütköznek.” |
> | „A felhasználók szeressék az új űrlapot.” | „A résztvevő első próbálkozásra helyesen tölti ki a kötelező mezőket, vagy a hibaüzenetből javítani tudja az adatot.” |
> | „Gyorsabb legyen a foglalás.” | „A résztvevő a foglalás után meg tudja mondani, hogy a foglalás létrejött-e, mikor, hol, és mi a következő lépés.” |
>
> Kis kutatásnál nem kell statisztikailag általánosítható mérőszámot ígérni. Az is értékes eredmény, ha három releváns résztvevő ugyanazon a ponton elakad, és a módosított prototípusban ez az elakadás megszűnik. A fontos az, hogy az állítást a minta korlátaihoz igazítsd: „a vizsgált három résztvevő közül mindhárman…”, nem „a felhasználók…”.
>
> ## Példa: az orvosi rendelő online időpontkérése
>
> Egy háziorvosi rendelő azzal keres meg, hogy „kell egy chatbot a honlapra, mert túl sokan telefonálnak”. Ez megoldás. Kutatási kérdés lehet: miért telefonálnak a betegek, amikor van online időpontkérés? Tegyük fel, hogy az asszisztenssel folytatott beszélgetésből és néhány beteg meghallgatásából kiderül: a betegek elküldik az online kérést, de utána nem kapnak semmilyen visszajelzést, ezért egy nap múlva felhívják a rendelőt, hogy megkapták-e.
>
> A probléma új kerete: „Az online időpontot kérő beteg a kérés elküldése után biztos szeretne lenni abban, hogy a rendelő megkapta a kérését és mikor válaszol, de a rendszer semmilyen visszaigazolást nem ad, ezért telefonon érdeklődik, ami a rendelő vonalát is terheli.” Megvan a felhasználó (online időpontot kérő beteg), a helyzet (a kérés elküldése után), a cél (biztosnak lenni), az akadály (nincs visszaigazolás) és a következmény (telefonál, terhelve a rendelőt).
>
> Ebből már látszik, hogy a chatbot nem feltétlenül a jó irány. Első prototípus lehet egy egyértelmű visszaigazoló képernyő és e-mail („Megkaptuk a kérésedet. Két munkanapon belül válaszolunk SMS-ben.”). A sikerkritérium: a résztvevő a kérés elküldése után meg tudja mondani, megkapta-e a rendelő a kérést, és mikor és milyen csatornán várhat választ. A feltételezési térkép legkockázatosabb sora pedig: „a telefonhívások nagy része az elküldött kérésekre vonatkozik”. Ezt a rendelő hívásnaplójából vagy az asszisztens pár napos feljegyzéseiből lehet ellenőrizni.
>
> ## Gyakori tévhitek
>
> | Állítás | Pontosítás |
> |----|----|
> | „Minél részletesebb a problémamondat, annál jobb.” | A részlet akkor hasznos, ha kutatható vagy döntést befolyásol. A kitalált háttértörténet nem bizonyíték. |
> | „A sikerkritérium azonos a projektcélunkkal.” | A projektcél tág lehet; a sikerkritérium a konkrét tervezett feladat ellenőrzési módja. |
> | „Ha a résztvevő megoldotta, nincs probléma.” | Figyeld a kerülőutakat, a bizonytalanságot, a hibákat, és azt is, hogy értette-e a következményt. |
> | „A problémakeret végleges.” | Az első verzió munkahipotézis. A kutatás után valószínűleg módosul, és ez normális. |
>
> ## Röviden
>
> - Megoldás helyett problémát fogalmazunk: felhasználó, helyzet, cél, akadály, következmény.
> - A feltételezési térkép megmutatja, mi bizonyított és mi nem, és melyik tévedés lenne a legdrágább.
> - A sikerkritérium előre rögzített, megfigyelhető jel viselkedésre vagy megértésre, nem ízlésre; kis mintánál a megfogalmazás igazodjon a minta korlátaihoz.
>
> ## Ellenőrző kérdések
>
> 1.  Miért nem problémafelvetés a „készítsünk letisztult felületet”, és hogyan írnád át?
> 2.  Miért kell a sikerkritériumot a teszt előtt rögzíteni?
> 3.  Melyik feltételezésed lenne a legkockázatosabb, ha tévesnek bizonyulna, és hogyan ellenőriznéd?
> 4.  Hogyan szűkítenél egy túl nagy problémát egyetlen tesztelhető feladatra?
>
> 
>
> Jegyzetek
>
> 
>
> **Egyszerűsítések és korlátok**
>
> - A konferenciás és a rendelői példa kitalált; a feltételezési térkép oszlopai a tananyag egyszerűsített változatai.
>
> 
>
>

### Figma – FigJam alapok

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/01/01-04-figma-figjam/

##### Cél

Ezen az alkalmon FigJam boardon rendezed el a projekted kiinduló gondolatait. A FigJam a Figma ökoszisztéma közös, vizuális munkaterülete: ötletelésre, gondolattérképre, diagramokra és közös gondolkodásra való, még a felület tervezése előtt. A gyakorlat végére elkészül az 1. házi feladat boardja.

##### Mi a FigJam, és mikor használjuk?

A **FigJam-board** egy végtelen méretű, közösen szerkeszthető vászon. A fehér tábla és a cetlik digitális megfelelője, de rendezhető, linkelhető és mások is látják valós időben. Nem a board a fontos, hanem az, hogy a szétszórt gondolatok között látható kapcsolatokat teremtsen: lásd, mi tartozik össze, mi hiányzik, és mi bizonytalan.

Az alap építőkockák:

- **Sticky (cetli):** egy állítás, egy gondolat. Egy cetlire egy állítást írj: így később könnyebb átrendezni, csoportosítani, szavazni vagy elvetni.
- **Szekció (section):** keret, amelybe a kapcsolódó cetlik kerülnek. Külön szekciót érdemes nyitni a problémának, a felhasználónak, a feltételezéseknek és a nyitott kérdéseknek.
- **Összekötő (connector):** nyíl vagy vonal elemek között. A nyíl értelmet ad: „ez okozza”, „ez után jön”, „ettől függ”.
- **Alakzatok és szöveg:** egyszerű blokkok, címek, jegyzetek.
- **Szavazás, emojik, megjegyzések:** közös munkában a priorizálást és a visszajelzést segítik.

A FigJam két gyakori szerkezetet segít. A **gondolattérkép** egy központi fogalomból kiinduló, elágazó szerkezet; akkor hasznos, amikor még azt keresed, milyen témákat kell feltárni. A **folyamatábra** időbeli sorrendet mutat. A flow-ban ne a képernyők grafikai részleteit rajzold, hanem a döntéseket és a fontos állapotváltozásokat: „időpont keresése → szűrés → időpont kiválasztása → visszaigazolás”. A részletes feladatfolyamról az 5. fejezetben tanulunk; most elég, ha tudod, hogy a FigJam erre is alkalmas.

##### Feladat: az 1. házi feladat boardja

Kövesd a lépéseket. Egy-egy lépés néhány perc.

1.  **Hozz létre egy új FigJam-boardot** a saját Figma-fiókodban, és nevezd el (például „UX projekt – 1. kiindulás”).
2.  **Nyiss öt szekciót** a boardon: „Probléma”, „Felhasználó és helyzet”, „Célok és korlátok”, „Sikerkritérium”, „Feltételezések és nyitott kérdések”.
3.  **Írd be a problémát** egyetlen cetlin, a keret szerint: felhasználó, helyzet, cél, akadály, következmény. Ha nem fér egy cetlire, bontsd öt cetlire, és kösd össze őket.
4.  **Gyűjtsd össze a nézőpontokat:** külön színű cetlin a felhasználói célt, külön színűn a szervezeti célt, és külön a korlátot. A színekhez készíts rövid jelmagyarázatot.
5.  **Írd fel a sikerkritériumot** egy ellenőrizhető mondatban.
6.  **Készíts feltételezési térképet:** minden fontos állítást cetlire írj, és címkézd meg (kutatási adat, brief, szakmai szabály, feltételezés). Jelöld meg a legkockázatosabbat.
7.  **Kösd össze nyilakkal** a problémát, a felhasználót és a sikerkritériumot, hogy látszódjon a logikai lánc.
8.  **Készíts egy rövid pitch-szekciót:** egy mondat a problémáról, egy mondat arról, hogy mit szeretnél megtudni a következő fejezetben.
9.  **Oszd meg a boardot:** állítsd be, hogy a linkkel az oktató megnyithassa és kommentálhassa.

##### Ellenőrzőlista

- Minden cetli egyetlen állítást tartalmaz.
- A szekciók neve alapján mások is megértik a board szerkezetét.
- Legalább egy nyíl van, amely valódi kapcsolatot mutat (nem dekoráció).
- A feltételezések meg vannak jelölve.
- A board nyitva van a linkkel.

##### Tanulási források

- [Figma Learn – hivatalos súgó](https://help.figma.com/): keress rá a „FigJam” kifejezésre
- [FigJam – hivatalos oldal](https://www.figma.com/figjam/)

> **Megjegyzés**
>
> Jegyzetek

**Források és továbbolvasás**

- A külső linkek változhatnak; ha egy hivatkozás nem működik, keress rá a Figma Learn oldalán a témára.

### Házi feladat – Ötletkeresés és problémafeltárás

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/01/01-00-homework/

Készíts egy FigJam boardot egy saját ötletből, hobbidhoz vagy szakmai érdeklődésedhez kapcsolódó digitális termékről, szolgáltatásról, nonprofit vagy edukációs szoftverről. A cél még nem a kész megoldás, hanem egy világos, valós problémahelyzet első feltérképezése. Ez a board lesz a féléves projekted kiindulópontja, a következő házi feladatok erre épülnek.

##### Leadandó

- megosztható FigJam-link;
- a boardon sticky-kkel, nyilakkal és szekciókkal jelenjen meg: mi a konkrét probléma, kiket érint, milyen helyzetben jelentkezik, mi a felhasználó célja, mi a szervezet célja és mi a legfontosabb korlát;
- a probléma egy mondatos megfogalmazása a leckében tanult keretben (felhasználó, helyzet, cél, akadály, következmény);
- legalább egy ellenőrizhető sikerkritérium;
- feltételezési térkép: a legfontosabb állításaid mellett jelöld, honnan származnak (megfigyelés, brief, szakmai szabály, feltételezés), és melyik a legkockázatosabb;
- rövid, vizuális első pitch az ötlet lényegéről.

##### Értékelési szempontok

- A probléma megfigyelhető helyzet és feladat, nem általános téma és nem megoldásötlet.
- A felhasználói és a szervezeti cél külön szerepel.
- A sikerkritérium viselkedést vagy megértést ír le, nem ízlést.
- A board őszinte, rövid és áttekinthető; nem kell meggyőző értékesítési anyagnak lennie.

##### Tipp

Ha nem tudsz problémát választani, gondolj egy dologra, ami a héten bosszantott egy digitális szolgáltatásban (jegyvásárlás, időpontfoglalás, ügyintézés, tanulás). Az első ötlet nem végleges: a kutatás még módosíthatja.

---

## 2. fejezet — Felhasználói kutatás

### Felhasználói kutatás

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/02/02-00-overview/

Mielőtt megoldást tervezünk, meg kell értenünk az emberek helyzetét, célját és jelenlegi kerülőútjait. A fejezet megmutatja, hogyan alakítható a tervezési bizonytalanság kutatási kérdéssé, hogyan vezethető etikus és nem sugalmazó interjú, és hogyan lesz a nyers jegyzetekből bizonyítékokra épülő insight, persona és user journey. A gyakorlati lecke a FigJam-ben rendezett kutatási anyag elkészítését segíti.

- [Kutatási kérdés és módszerválasztás](https://pte-mik.github.io/info/ux-ui-hu/content/02/02-01-research-questions-and-methods/)
- [Interjú és megfigyelés](https://pte-mik.github.io/info/ux-ui-hu/content/02/02-02-interviews-and-observation/)
- [Insightok, persona és user journey](https://pte-mik.github.io/info/ux-ui-hu/content/02/02-03-insights-personas-and-journeys/)
- [Figma – FigJam: affinity map és journey map](https://pte-mik.github.io/info/ux-ui-hu/content/02/02-04-figma-figjam-affinity-and-journey/)

### Kutatási kérdés és módszerválasztás

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/02/02-01-research-questions-and-methods/

##### Célok

A lecke végére egy tervezési bizonytalanságot kutatási kérdéssé tudsz alakítani, a kérdéshez arányos kutatási módszert tudsz választani, és fel tudod ismerni, mikor ad egy kutatási eredmény viselkedési bizonyítékot, és mikor csak véleményt vagy feltételezést.

##### Miért kutatunk?

Az első fejezetben megfogalmaztál egy problémát, és kijelöltél néhány kockázatos feltételezést. A kutatás feladata ezek ellenőrzése. Fontos, hogy ne gyűjtsünk adatot csak azért, mert „kutatni kell”. A kutatás akkor jó, ha egy döntés előtt csökkenti a bizonytalanságot. Ha egy kérdésre a válasz nem változtat a terven, akkor nem érdemes feltenni.

Ezt a szemléletet érdemes a kutatás kezdetén kimondani, mert a kutatás drága: időbe kerül, és a résztvevők idejébe is. Aki a kutatást egy döntéshez köti, az tudja, mikor hagyhatja abba, és tudja, mit kell a végén megmutatnia.

##### A kutatás célja: bizonytalanság csökkentése

> **Megjegyzés**
>
> Kulcsgondolat

> **Megjegyzés**
>
> A felhasználói kutatás nem attól jó, hogy sok kérdést teszünk fel, és nem attól, hogy a végén szép diagram készül. A cél az, hogy olyan döntést hozzunk, amelyhez korábban nem volt elég tudásunk. A kutatási kérdés ezért mindig egy tervezési kockázathoz kapcsolódik.
>
> Az **UX-kutatás** (user research) olyan módszerek összessége, amelyekkel a felhasználók viselkedését, szükségleteit és motivációit tanulmányozzuk, hogy megalapozottabb tervezési döntést hozhassunk.
>
> A **kutatási kérdés** olyan nyitott kérdés, amelynek megválaszolása tervezési döntést befolyásol. Fontos különbség: a kutatási kérdés a *csapatnak* szól, nem a résztvevőnek. A résztvevőnek feltett interjúkérdések (következő lecke) ebből vezetődnek le. Egy online hírportál csapata például azt szeretné tudni, miért mondják le az olvasók az előfizetésüket. Nem az a hasznos kérdés, hogy „Tetszene-e az olvasóknak egy új előfizetési csomag?”, mert erre könnyű udvarias igennel válaszolni, és nem tudunk meg belőle semmit a lemondás okáról. Jobb kutatási kérdések:
>
> - Milyen helyzetben döntenek az olvasók a lemondás mellett?
> - Mit olvasnak, és milyen gyakran, az előfizetés utolsó heteiben?
> - Mit használnak helyette a lemondás után?
> - Mit tudnak arról, mire jogosít az előfizetés?
>
> Ezekből a válaszokból tartalmi, szerkezeti és üzleti döntések következhetnek.
>
> ### Mitől jó egy kutatási kérdés?
>
> Egy kérdés akkor jó, ha elég szűk ahhoz, hogy kutatható legyen, de nem sugallja előre a választ. Hasonlítsuk össze:
>
> | Gyenge kérdés | Miért gyenge? | Jobb változat |
> |----|----|----|
> | „Fizetnének-e többet egy reklámmentes változatért?” | Hipotetikus; a jövőbeli szándékot rosszul jósolják az emberek | „Mikor és miért fizettek utoljára digitális tartalomért?” |
> | „Miért nem tetszik nekik a cikkoldal?” | Feltételezi, hogy a cikkoldal a probléma | „Hogyan néz ki egy átlagos olvasási alkalom az elejétől a végéig?” |
> | „Mennyire zavarja őket az ár?” | Sugallja, hogy az ár zavarja őket | „Mi alapján döntöttek a lemondásról?” |
>
> A gyenge kérdések közös jellemzője, hogy vagy jövőbeli szándékot kérdeznek (amit az emberek rosszul jósolnak meg), vagy előre eldöntik az okot.
>
> ## Felfedező, értékelő és mérő kutatás
>
> A kutatás célja alapján három gyakori típust különböztethetünk meg.
>
> **Felfedező kutatás** akkor kell, amikor még nem értjük a helyzetet. Ilyenkor célok, szokások, akadályok, nyelvhasználat és kerülőutak érdekelnek. Jó módszer lehet a félig strukturált interjú, a kontextusos megfigyelés vagy a meglévő ügyfélszolgálati visszajelzések elemzése. A projekt elején ez a legfontosabb.
>
> **Értékelő kutatás** akkor kell, amikor már van terv vagy prototípus. Ilyenkor azt vizsgáljuk, eléri-e a felhasználó a célt, érti-e a tartalmat, megtalálja-e a funkciót. Ide tartozik a használhatósági teszt, a fa-teszt vagy egy kattintható prototípus bejárása. Ezzel a 8. fejezetben foglalkozunk részletesen.
>
> **Mérő kutatás** azt próbálja megérteni, milyen gyakori valami, vagy összehasonlít két lehetőséget. A kérdőív, az analitika vagy a kísérlet (például A/B teszt, amelyben a felhasználók két csoportja a felület két változatát látja) hasznos lehet, de csak akkor, ha a minta és a mérés módja alkalmas a kérdésre. Három beszélgetésből nem lehet százalékot állítani; viszont három hasonló elakadás erős jelzés lehet egy prototípus javításához.
>
> ## Kvalitatív és kvantitatív adat
>
> A kutatási adat két fő csoportba esik.
>
> |  | Kvalitatív | Kvantitatív |
> |----|----|----|
> | Mit mutat? | Miért és hogyan történik valami | Mennyi, milyen gyakran |
> | Tipikus módszer | Interjú, megfigyelés, naplóvezetés | Kérdőív, analitika, A/B teszt |
> | Minta | Kicsi (néhány ember), mélyen | Nagy, statisztikai következtetéshez |
> | Erőssége | Új problémák, okok felfedezése | Arányok, trendek, összehasonlítás |
> | Veszélye | Nem általánosítható | Nem tárja fel az okot |
>
> A kettő kiegészíti egymást: a kvantitatív adat megmutatja, **hol** van gond, a kvalitatív megmutatja, **miért**. A hírportál analitikája például megmutathatja, hogy a lemondók nagy része az előfizetés második hónapjában lép ki, és előtte hetekig alig nyitott meg cikket. Azt viszont nem mondja meg, miért: elfelejtették, hogy előfizetnek? Nem találták az érdekes tartalmat? Más forrásból tájékozódnak? Erre az interjú ad választ.
>
> Egy féléves hallgatói projektben szinte mindig a kvalitatív módszerek a megfelelők, mert gyorsan és kis erőforrással is tanulságosak.
>
> ## Módszert a kérdéshez válasszunk
>
> A **módszer** a kutatási kérdés megválaszolására választott eljárás. Az alábbiak a leggyakoribbak:
>
> - **Interjú:** a múltbeli helyzetek, motivációk és a felhasználó saját szavainak megértésére alkalmas. Gyors és rugalmas, de az emberek utólag racionalizálnak: szebb, logikusabb történetet mesélnek, mint ami történt.
> - **Megfigyelés:** azt mutatja meg, mit tesz valaki ténylegesen, amikor feladatot végez; ez gyakran más, mint amit utólag elmond.
> - **Kérdőív:** nagyobb mintán ismert mintázatok ellenőrzésére jó, de rosszul tár fel új problémát, mert a kérdéseket és a válaszlehetőségeket előre nekünk kell kitalálnunk.
> - **Meglévő adatok elemzése:** analitika, ügyfélszolgálati jegyek, alkalmazásbolti értékelések. Olcsó, és megmutatja, hol érdemes mélyebbre ásni.
> - **Meglévő megoldások vizsgálata** (versenytárs- vagy asztali kutatás): megnézed, hogyan oldják meg ma ugyanezt a feladatot mások. Sok kérdést előre tisztáz.
> - **Használhatósági teszt:** nem azt mondja meg, hogy kell-e a termék, hanem azt, hogy a választott megoldás működik-e a feladatban.
>
> Egy kis hallgatói projektben gyakran a kutatási idő a legnagyobb korlát. Ilyenkor nem a módszerek számát kell növelni, hanem a kérdést kell pontosítani. Három releváns, jól dokumentált beszélgetés többet érhet, mint ötven válasz egy olyan kérdőívből, amely csak azt méri, hogy az emberek elvileg szeretik-e az ötletet.
>
> ## Kutatási terv minimális formában
>
> Már egy rövid kutatáshoz is készíts egyoldalas tervet. Tartalmazza:
>
> 1.  A döntést, amelyhez tudás kell.
> 2.  A kutatási kérdéseket és a hozzájuk tartozó feltételezéseket.
> 3.  A résztvevő leírását a feladat szempontjából.
> 4.  A módszert, az időkeretet és az adatkezelés módját.
> 5.  Azt, hogy mi számít elég bizonyítéknak a következő tervezési lépéshez.
>
> Ez nem bürokrácia. Segít elkerülni, hogy az interjú közben termékbemutatóvá váljon a beszélgetés, vagy hogy utólag a legemlékezetesebb idézet alapján hozzunk döntést.
>
> ## Példa: miért mondják le az előfizetést?
>
> A hírportál csapata egy kockázatos feltételezéssel indul: „Az olvasók az ár miatt mondják le az előfizetést.” Ha ez igaz, kedvezményt kell adni; ha nem, a kedvezmény csak bevételt veszít.
>
> - **Döntés, amelyhez tudás kell:** a lemondás megakadályozására árengedményt adjanak, vagy a tartalom elérhetőségén és az előfizetés értékének láthatóságán változtassanak.
> - **Kutatási kérdések:** Milyen helyzetben döntenek a lemondás mellett? Mit olvasnak az utolsó hetekben? Mit tudnak arról, mire jogosít az előfizetés?
> - **Módszer:** először az analitika (melyik hónapban mondanak le, mennyit olvasnak előtte), utána öt félig strukturált interjú olyan olvasóval, aki az elmúlt három hónapban mondta le az előfizetését, egyenként 30 percben, a lemondás felidézésével.
> - **Adatkezelés:** névtelen jegyzetek, felvétel csak külön hozzájárulással, a jegyzeteket a projekt végén törlik.
> - **Elég bizonyíték:** ha az öt interjúból legalább háromban ugyanaz az ok jelenik meg, és az analitika mintázata is ezt támasztja alá.
>
> A két módszer egymást ellenőrzi. Ha az analitika azt mutatja, hogy a lemondók előtte alig olvastak, az interjúkban pedig azt mondják, hogy „nem éreztem, hogy használom”, akkor az ár valószínűleg nem a fő ok, és a kedvezmény nem oldaná meg a problémát.
>
> ## Gyakori tévhitek
>
> | Állítás | Pontosítás |
> |----|----|
> | „A kutatás célja, hogy igazolja az ötletemet.” | A kutatás akkor hasznos, ha megcáfolhatja vagy módosíthatja a feltételezést is. |
> | „A kérdőív objektív, az interjú szubjektív.” | Minden módszernek vannak torzításai: a kérdőívben a kérdés megfogalmazása és a válaszadók kiválasztása, az interjúban a kérdező viselkedése befolyásolhatja az eredményt. |
> | „Kis mintából semmit nem lehet tanulni.” | Általános arányokat nem lehet becsülni, de ismétlődő feladatbeli akadályokat igenis lehet azonosítani. |
> | „A felhasználók megmondják, mit építsünk.” | A helyzetüket, nehézségüket és szavaikat megismerjük tőlük; a megoldás megtervezése a tervező feladata. |
>
> ## Röviden
>
> - A kutatás célja döntés előtti bizonytalanság csökkentése; a jó kutatási kérdés nyitott, szűk, nem sugall választ, és tervezési kockázathoz kötődik.
> - A módszert a kérdés határozza meg (feltárás, értékelés vagy mérés); a kvantitatív adat a „hol”-t, a kvalitatív a „miért”-et mutatja.
> - Már egy rövid kutatásnak is legyen egyoldalas terve, benne azzal, mi számít elég bizonyítéknak.
>
> ## Ellenőrző kérdések
>
> 1.  Melyik tervezési döntésedhez nincs még elég bizonyíték, és milyen kutatási kérdés következik belőle?
> 2.  Miért nem jó kutatási kérdés az, hogy „Használnál-e egy ilyen appot?”
> 3.  Hogyan egészítené ki egymást egy analitikai adat és egy interjú a saját projektedben?
> 4.  Mitől lenne arányos a kutatásod a rendelkezésre álló idővel?
>
> 
>
> Jegyzetek
>
> 
>
> **Források és továbbolvasás**
>
> - Erika Hall: *Just Enough Research* (2. kiadás, 2019). Rövid, gyakorlatias könyv a döntéshez kötött kutatásról, angolul.
> - [When to Use Which User-Experience Research Methods (Nielsen Norman Group)](https://www.nngroup.com/articles/which-ux-research-methods/) – a módszerek áttekintése, angolul.
>
> **Egyszerűsítések és korlátok**
>
> - A hírportál példája kitalált; az „öt interjúból legalább három” küszöb a tananyag választása, nem általános szabály.
>
> 
>
>

### Interjú és megfigyelés

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/02/02-02-interviews-and-observation/

##### Célok

A lecke végére rövid, etikus és nem sugalmazó kutatási beszélgetést tudsz vezetni. El tudod különíteni a résztvevő idézetét, a megfigyelhető viselkedést és a saját értelmezésedet, és érted, miért fontos a múltbeli, konkrét helyzetekről kérdezni.

##### Miért nehéz jól kérdezni?

Az interjú első ránézésre egyszerű: leülsz valakivel és beszélgetsz. A gyakorlatban viszont három dolog rontja el a legtöbbször. Az emberek udvariasak, ezért azt mondják, amit szerintük hallani akarsz. Az emberek rosszul jósolják meg a saját jövőbeli viselkedésüket („igen, biztosan használnám”). És mi magunk is hajlamosak vagyunk a kérdéssel sugallni a választ, különösen, ha már van egy kedvenc ötletünk.

Az interjútechnika ezek ellen épített eszköztár. Nem bonyolult, de gyakorolni kell, mert a természetes beszélgetési reflexeink (segíteni, egyetérteni, megmagyarázni) éppen az ellenkezőjét teszik annak, amire szükség van.

##### Beszélgetés, nem kihallgatás

> **Megjegyzés**
>
> Kulcsgondolat

> **Megjegyzés**
>
> A jó kutatási interjú célja nem az, hogy a résztvevő „helyes” választ adjon, és nem is az, hogy kedvelje a tervező ötletét. A cél a valós helyzet megértése. Kezdd rövid bemutatkozással: mondd el, hogy a folyamatot vizsgálod, a válaszait bizalmasan kezeled, és bármely kérdést átugorhat. Ne ígérj olyan funkciót vagy megoldást, amelyről még nem született döntés.
>
> A **felhasználói interjú** a kutatás azon formája, amelyben a kutató egy résztvevőt a tapasztalatairól, szokásairól és döntéseiről kérdez. A **félig strukturált interjú** előre meghatározott témákra épül, de követi a beszélgetés természetes folyását: van vezérfonal, de nincs kötött kérdéssor.
>
> ### A múltbeli példa ereje
>
> Az általános vélemények helyett kérj múltbeli, konkrét példát. A „Szoktál online élelmiszert rendelni?” kérdés után jöhet: „Mesélnél a legutóbbi alkalomról? Mi indította el? Mit csináltál először? Hol voltál bizonytalan?” A részletek (megnyitott fülek, képernyőképek, megkérdezett családtag, félbehagyott lépés) gyakran többet mutatnak, mint az összegző ítélet.
>
> Miért működik ez? Mert a megtörtént eseményt az ember felidézi, a jövőbeli szándékot viszont kitalálja. A felidézés is torzulhat, de lényegesen kevésbé, mint a tippelés. Rob Fitzpatrick erről szóló könyve ezt egy egyszerű szabályba sűríti: a múltról és a konkrét viselkedésről kérdezz, ne a véleményről és a jövőről, és ne a saját ötletedről beszélj.
>
> Hasonlítsd össze ugyanannak a témának két megközelítését:
>
> | Rossz kérdés | Mi a baj vele? | Jobb kérdés |
> |----|----|----|
> | „Használnál egy appot, amely automatikusan összeállítja a heti bevásárlólistát?” | Jövőbeli, és a saját ötletünket mutatja be | „Hogyan állítottad össze a legutóbbi rendelésed listáját?” |
> | „Mennyire zavaró, hogy nincs raktáron a termék?” | Sugallja, hogy zavaró | „Mi történt, amikor valami nem volt kapható?” |
> | „Gyakran rendelsz online?” | Általánosít; a „gyakran” mindenkinek mást jelent | „Mikor rendeltél utoljára, és mi volt benne?” |
>
> ### Az interjú felépítése
>
> 1.  **Bemutatkozás és hozzájárulás:** mondd el, miről szól a beszélgetés, hogy nincs jó vagy rossz válasz, hogy bármikor megállhatnak, és kérd a hozzájárulást a jegyzeteléshez.
> 2.  **Bemelegítés:** könnyű kérdések a résztvevő hátteréről, a feladathoz való viszonyáról.
> 3.  **Fő rész:** a legutóbbi konkrét alkalom felidézése, részletes követéssel.
> 4.  **Lezárás:** „Van valami, amit nem kérdeztem, de fontos lenne?”, és köszönet.
>
> ## Kérdezéstechnika
>
> A **vezető kérdés** olyan kérdés, amely a kívánt választ sugallja. „Zavaró volt, hogy ilyen eldugott a szállítási díj?” már azt üzeni, mit kellene éreznie a résztvevőnek. A semleges változat: „Mikor derült ki számodra a szállítási díj?”
>
> Néhány szabály:
>
> - **Használj nyitott kérdéseket:** „Mi történt?”, „Hogyan döntöttél?”, „Mit vártál volna itt?”
> - **Kerüld az összetett kérdést:** a „Könnyű volt és gyors volt?” két kérdés egyben; a válaszoló az egyiket igennek, a másikat nemnek érezheti.
> - **A „miért?” óvatosan:** önmagában néha számonkérőnek hangzik. Jobb: „Mi volt ebben fontos neked?” vagy „Mi alapján választottad ezt?”
> - **Kövesd az érdekes részleteket:** ha a résztvevő valami meglepőt mond, kérdezz rá: „Ezt mesélnéd bővebben?”
> - **Ne vitatkozz, ne javítsd ki, ne magyarázd el a rendszert.** Ha a résztvevő félreért valamit, az maga az adat.
> - **Használd a csendet:** ha kivárod a következő mondatot, gyakran jön még egy fontos részlet.
>
> ## Megfigyelés és gondolkodás hangosan
>
> A **megfigyeléses kutatás** során nemcsak hallgatod, hanem nézed is, mit csinál a résztvevő egy feladatban. Ha valaki megmutatja, hogyan állítja össze a bevásárlólistáját, látod, melyik információt keresi először, mit hagy ki, mikor áll meg vagy tér vissza. Ez gyakran mást mutat, mint amit utólag elmesél. A legerősebb változata a **kontextusos megfigyelés** (contextual inquiry), amikor a résztvevő a saját környezetében, a saját eszközén végzi a valódi feladatot: otthon, a konyhában, a hűtő előtt állva.
>
> A **gondolkodás hangosan** (think aloud) olyan módszer, amelyben a résztvevő a feladat közben kimondja a várakozásait és értelmezéseit. Kérheted: „Mondd el, mit keresel vagy mit vársz.” De ne követeld a folyamatos beszédet: a feladat és a megfigyelés fontosabb. A használhatósági teszteknél (8. fejezet) ugyanezt a módszert fogjuk használni.
>
> ## Jegyzetelés: idézet, megfigyelés, értelmezés
>
> A jegyzetben háromféle elemet különíts el, mert ezek összekeverése a kutatás leggyakoribb hibája.
>
> | Fajta | Példa | Miért külön? |
> |----|----|----|
> | **Idézet** | „Mindig elfelejtek valamit, és utána rendelhetek újra.” | Szó szerinti bizonyíték |
> | **Megfigyelés** | A résztvevő a hűtő tartalmát lefényképezte, és a fotóról írta át a listát | Ellenőrizhető viselkedés |
> | **Értelmezés** | A lista összeállítása emlékezetből nehéz, ezért külső segédletre támaszkodik | A te következtetésed; hipotézis, nem tény |
>
> Az értelmezés nem rossz, de külön kell jelölni, mert később több adatból meg kell erősíteni, vagy el kell vetni.
>
> ## Etika és adatkezelés
>
> Ne kérj szükségtelen személyes, egészségügyi, pénzügyi vagy más érzékeny adatot. Egy bevásárlásról szóló beszélgetésben is felszínre kerülhet érzékeny információ (étrend, betegség, anyagi helyzet); ezt ne kérdezd, és ha a résztvevő magától mondja, ne jegyezd fel részletesen. Ha képernyőmegosztás történik, a résztvevő bármikor leállíthatja, és ne kérd, hogy éles jelszót vagy privát üzenetet mutasson. Rövid jegyzetnél is jelöld, ki fér hozzá, és meddig őrzöd meg. Felvételt csak kifejezett engedéllyel készíts. A kutatásban a résztvevő ideje és bizalma erőforrás, nem ingyenes tesztanyag.
>
> ## Példa: interjú az online élelmiszer-rendelésről
>
> Egy csapat azt vizsgálja, hogyan rendelnek a családok online élelmiszert. A résztvevő, Laura, arról mesél, hogyan rendelt múlt szombaton. A kutató nem azt kérdezi, hogy „Jó lenne-e egy automatikus listakészítő?”, hanem: „Mesélnél a szombati rendelésről? Mikor kezdtél hozzá?”
>
> Laura elmondja, hogy a hűtőről fotót készített, a családi csevegőcsoportban megkérdezte, ki mit kér, majd a webáruház „Korábbi rendeléseim” oldaláról próbálta újra kosárba tenni a szokásos termékeket. Amikor a kutató megkérdezi, mi volt a legbizonytalanabb pillanat, azt mondja: „Amikor a kiszállításkor kiderült, hogy a joghurt helyett mást hoztak. Nem láttam, hogy cserélhetnek.”
>
> A jegyzet:
>
> - **Idézet:** „Nem láttam, hogy cserélhetnek.”
> - **Megfigyelés:** a listát három forrásból (fotó, csevegés, korábbi rendelés) állította össze; a helyettesítési beállítást nem találta meg utólag sem.
> - **Értelmezés (hipotézis):** a termékhelyettesítés szabálya nem látható a rendelés során; további interjúkkal ellenőrizendő.
>
> A kutató itt nem javasolt megoldást („Jó lenne egy jelölő a kosárban?”), és nem magyarázta el Laurának, hol van a beállítás. A megoldás későbbi lépés, a félreértés pedig maga az adat.
>
> ## Gyakori tévhitek
>
> | Állítás | Pontosítás |
> |----|----|
> | „Az interjú akkor jó, ha a résztvevő sokat beszél az ötletemről.” | A cél a résztvevő helyzetének megértése, nem az ötlet véleményeztetése. |
> | „Ha a résztvevő azt mondja, hogy jó ötlet, az bizonyíték.” | Az udvarias vélemény nem viselkedési bizonyíték. |
> | „Segítsek, ha elakad vagy félreért valamit.” | A kutatás célja a megfigyelés. Az elakadás és a félreértés adat. |
>
> ## Röviden
>
> - Múltbeli, konkrét helyzetekről kérdezz, ne jövőbeli szándékról; kerüld a vezető és összetett kérdéseket.
> - Figyeld a viselkedést is, mert gyakran eltér az elmondottaktól; a jegyzetben mindig külön legyen az idézet, a megfigyelés és az értelmezés.
> - Védd a résztvevő adatait és bizalmát: csak a szükséges adatot kérd, és ne ígérj megoldást.
>
> ## Ellenőrző kérdések
>
> 1.  Miért hasznosabb múltbeli példáról kérdezni, mint jövőbeli szándékról?
> 2.  Írj át egy vezető kérdést semleges kérdéssé, és indokold, mi változott.
> 3.  Melyik a megfigyelés és melyik az értelmezés: „A résztvevő két percig kereste a szállítási díjat”; „a kosároldal rosszul van felépítve”?
> 4.  Milyen személyes adatot nem szükséges gyűjtened a projektedhez, és mit teszel, ha a résztvevő mégis elmondja?
>
> 
>
> Jegyzetek
>
> 
>
> **Források és továbbolvasás**
>
> - Rob Fitzpatrick: *The Mom Test* (2013). Rövid könyv arról, hogyan kérdezzünk úgy, hogy az emberek ne udvariasságból válaszoljanak, angolul.
> - Steve Portigal: *Interviewing Users* (2. kiadás, 2023). Az interjútechnika részletes gyakorlati kézikönyve, angolul.
>
> **Egyszerűsítések és korlátok**
>
> - Az élelmiszer-rendelési példa kitalált.
>
> 
>
>

### Insightok, persona és user journey

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/02/02-03-insights-personas-and-journeys/

##### Célok

A lecke végére nyers kutatási jegyzetekből mintázatot tudsz keresni, és az idézetet, megfigyelést tervezési insighttá tudod alakítani. Olyan personát és user journey-t tudsz készíteni, amely döntésekhez használható, nem pedig kitalált életrajz.

##### Miért nem elég a jegyzet?

Egy interjú vagy megfigyelés után sok anyagod lesz: idézetek, részletek, benyomások. Könnyű a legerősebb vagy a legutóbbi mondatra emlékezni, és abból következtetni. Ez torzít: a legérdekesebb történet nem feltétlenül a legjellemzőbb. Az elemzés célja, hogy több forrásból származó jelet rendezzünk, és csak azt tekintsük eredménynek, ami ismétlődik, vagy ami súlyos következménnyel jár.

Három eszközt tanulunk. Az affinity map a nyers anyag **rendezésére** való, az insight az **értelmezésére**, a persona és a journey map pedig a kutatás **sűrítésére**, olyan formában, amelyhez a csapat a későbbi döntéseknél vissza tud nyúlni.

##### A jegyzet még nem eredmény

> **Megjegyzés**
>
> Kulcsgondolat

> **Megjegyzés**
>
> Az elemzés célja, hogy több forrásból származó jelet rendezzünk: milyen célt említenek, milyen körülmény ismétlődik, milyen nyelvet használnak, hol fordul elő ugyanaz a kerülőút. A rendezés mindig őrizze meg a kapcsolatot az eredeti bizonyítékkal, hogy bármikor vissza lehessen keresni, ki mondta és mit.
>
> ### Affinity mapping
>
> Az **affinity map** (hasonlósági térkép) a nyers jegyzetek csoportosítása. A lépések:
>
> 1.  **Egy cetli, egy megfigyelés vagy idézet.** Jelöld, melyik résztvevőtől származik (R1, R2…).
> 2.  **Csoportosítsd a hasonlókat** anélkül, hogy előre kitalált kategóriákat használnál. Hagyd, hogy a csoportok a cetlikből alakuljanak ki.
> 3.  **Nevezd el a csoportokat** egy-egy állítással, ne témacímkével: nem „Szállítás”, hanem „A szállítási idősávról csak a rendelés végén derül ki, hogy nem jó”.
> 4.  **Számold meg, hány különböző résztvevő** szerepel a csoportban, és nézd meg, vannak-e ellenpéldák.
>
> Ha három ember azt mondja, hogy „nem tudtam, kit kérdezzek”, ez még nem jelenti, hogy chatablak kell. Először azt kérdezd: milyen információ hiányzott? Kihez fordulhattak volna? Miért nem volt ez látható vagy bizalomkeltő?
>
> ## Mitől insight egy insight?
>
> Az **insight** bizonyítékokra épülő felismerés, amely megmagyaráz egy viselkedési mintát, és tervezési következményhez vezet. Három dolgot különböztess meg:
>
> |  | Példa | Miért (nem) insight? |
> |----|----|----|
> | **Megfigyelés** | „Hárman több forrásból állították össze a listát.” | Tény, de nem magyaráz |
> | **Kívánság** | „Szeretnének egyszerűbb rendelést.” | Nem mondja meg, mit és miért |
> | **Insight** | „A családi rendelést nem egy ember állítja össze, hanem több családtag kéréséből gyűlik össze; a webáruház viszont egyetlen ember egyetlen alkalommal elvégzett feladataként kezeli, ezért a résztvevők a rendszeren kívül gyűjtik a tételeket, és közben kimaradnak dolgok.” | Megmagyaráz, és tervezési irányt ad |
>
> Hasznos sablon: **megfigyelés → értelmezés → tervezési következmény.** Így az insight nem válik véleménnyé, és a csapat vissza tudja követni, milyen adatból indult ki. Ha csak egy résztvevőnél láttál valamit, azt is írd le, de jelöld kivételként vagy további vizsgálatra váró jelzésként.
>
> ### Prioritás és ellenpélda
>
> Nem minden insight egyformán fontos. Priorizáláskor vizsgáld a felhasználói hatást, a gyakoriságot, a hiba következményét és a megoldás bizonytalanságát. Az ellenpélda is értékes: ha valaki gond nélkül elvégzi a feladatot, keresd meg, milyen előzetes tudás, eszköz vagy helyzet segítette. Lehet, hogy nem a felület működött jól, hanem ő már ismerte a rendszert, vagy egyedül él, és nincs kivel egyeztetnie.
>
> ## Persona mint döntési eszköz
>
> A **persona** kutatási mintázatokból levezetett, döntést segítő célfelhasználó-leírás. A persona nem „Nóra, 34 éves, szereti a kávét”. A demográfia önmagában ritkán mondja meg, hogyan tervezzünk. Hasznos persona a feladat szempontjából írja le:
>
> - **a helyzetet:** mikor és hol végzi a feladatot;
> - **a célt:** mit szeretne elérni;
> - **a tudást és az eszközt:** mit ismer, milyen készüléket használ;
> - **a korlátot:** mi nehezíti (idő, figyelem, nyelv, mások bevonása);
> - **a kockázatot:** mitől tart, mi a hiba következménye.
>
> Például: „Hétvégente a családi bevásárlást intéző szülő, akinek a rendelést három családtag kéréséből kell összeraknia, általában este, a telefonján, és attól tart, hogy valami kimarad, vagy olyan helyettesítő terméket kap, amelyet a gyerekek nem esznek meg.” Ez rögtön felvet tervezési kérdéseket a közös listáról, a helyettesítés szabályáról és a rendelés lezárásáról.
>
> Egy projektben általában egy elsődleges célfelhasználó elég. Ha több szerepet nevezel meg, írd le, melyik feladatban ki az elsődleges, és mi történik konfliktus esetén. Ne csinálj personát minden idézetből; a persona a fontos mintázatokat sűríti. Ha nevet és arcot adsz neki, mert ez segít a csapatnak, ne kerüljön hangsúlyba: a lényeg a helyzet és a döntés, nem a karakter.
>
> Fontos határ: kutatás nélkül a persona csak feltételezett karakter. Ahol a persona egy eleme nem kutatásból származik, jelöld egyértelműen feltevésként.
>
> ## User journey map
>
> A **user journey** (felhasználói út) egy konkrét feladat lépéseit mutatja a felhasználó nézőpontjából, az elejétől a végéig, az érzésekkel és a fájdalompontokkal együtt. A **journey map** ennek vizuális megjelenítése. A **fájdalompont** (pain point) az a lépés, ahol a felhasználó elakad, bizonytalanná válik vagy kárt szenved.
>
> Tipikus rács (a sorok a szempontok, az oszlopok a szakaszok):
>
> |  | Gyűjtés | Kosár | Fizetés és idősáv | Átvétel | Utána |
> |----|----|----|----|----|----|
> | **Lépések** | Fotó, csevegés, korábbi rendelés | Tételek egyenkénti keresése | Idősáv választása | Csomag átvétele | Hiányzó tétel pótlása |
> | **Gondolatok** | „Ki mit kért?” | „Ezt a joghurtot vettük múltkor?” | „Miért csak csütörtökre van hely?” | „Mit hoztak helyette?” | „Megint el kell mennem a boltba.” |
> | **Érzés** | Szétszórt | Türelmetlen | Bosszús | Csalódott | Fáradt |
> | **Fájdalompont** | Több forrás | Lassú újrakeresés | Késői idősáv-információ | Váratlan helyettesítés | Kimaradt tétel |
> | **Lehetőség** | Közös lista | Korábbi kosár egy lépésben | Idősáv az elején | Helyettesítési szabály tételenként | Pótrendelés |
>
> A journey **egyetlen, jól körülhatárolt feladatot** kövessen. Ha egyszerre több feladatot mutat, nem fog látszani, hol van a legnagyobb baj. Az érzésgörbét a kutatásból vezesd le, azokból az idézetekből és megfigyelésekből, amelyek bizonytalanságot, megkönnyebbülést vagy frusztrációt mutattak; ne találd ki.
>
> Az érzésgörbét a Mermaid `journey` diagramja is megjeleníti: minden lépés kap egy 1–5 közötti értékelést (5 a legjobb).
>
> ```
> journey
>     title Családi élelmiszer-rendelés
>     section Előkészítés
>       Lista összegyűjtése: 2: Szülő
>       Kosár összerakása: 3: Szülő
>     section Lezárás
>       Idősáv választása: 2: Szülő
>       Átvétel: 1: Szülő
>       Pótlás a boltban: 2: Szülő
> ```
>
> Az ábra mélypontja az átvétel: ekkor derül ki a váratlan helyettesítés. Ez jelöli ki, hol érdemes először beavatkozni.
>
> A journey a user flow (5. fejezet) előzménye: a journey **a felhasználó tapasztalatát** írja le, a flow pedig **a rendszer és a felhasználó lépéseit** tervezi meg.
>
> ## Példa: az élelmiszer-rendelés kutatásának elemzése
>
> Az előző leckében elkezdett kutatás öt interjúval zárult. Az affinity mapen négy csoport alakul ki:
>
> 1.  „A listát a család több tagjától, több forrásból kell összegyűjteni” (R1, R2, R4, R5 – négy résztvevő).
> 2.  „A helyettesítő termékről csak átvételkor derül ki, hogy nem jó” (R1, R3, R5 – három résztvevő).
> 3.  „A szabad idősávok csak a fizetés előtt láthatók” (R2, R3 – két résztvevő).
> 4.  „A korábbi rendelés megismétlése jól működik” (R4 – egy résztvevő, ellenpélda: ő egyedül él, nincs kivel egyeztetnie).
>
> A legerősebb insight az első csoportból (megfigyelés → értelmezés → következmény):
>
> - *Megfigyelés:* öt résztvevőből négy a webáruházon kívül gyűjtötte a tételeket (fotó, csevegés, papír), és háromnál maradt ki valami.
> - *Értelmezés:* a rendelés valójában közös feladat, a felület viszont egyéni feladatként kezeli.
> - *Tervezési következmény:* érdemes megvizsgálni, hogyan tudnának a családtagok a rendelés lezárása előtt tételeket hozzáadni a kosárhoz.
>
> A második csoport kisebb, de súlyosabb következményű (a család nem azt kapja, amit szeretne), ezért külön insightként kezeljük. A negyedik csoport ellenpélda: azt mutatja, hogy a probléma a közös rendelésekre jellemző, nem minden vásárlóra.
>
> ## Gyakori tévhitek
>
> | Állítás | Pontosítás |
> |----|----|
> | „A persona helyettesíti a kutatást.” | A persona a kutatás utáni összegzés; kutatás nélkül csak feltételezett karakter. |
> | „Minden kérésből funkció lesz.” | A kérés mögötti cél és akadály fontosabb, mint a résztvevő által javasolt megoldás. |
> | „A legtöbb említés mindig a legfontosabb.” | Egy ritkább, de súlyos következményű hiba (például rossz fizetési döntés) kiemelt lehet. |
> | „A journey map egy szép infografika.” | A journey map döntéseket támogat: megmutatja, hol van a legnagyobb fájdalompont és lehetőség. |
>
> ## Röviden
>
> - A jegyzetet előbb rendezd (affinity map), és csak azután értelmezd; az insight megfigyelésből és értelmezésből tervezési következményt vezet le.
> - A persona a feladat szempontjából írja le a helyzetet, a célt, a tudást, a korlátot és a kockázatot, nem a demográfiát.
> - A journey map egyetlen feladat tapasztalatát mutatja lépésekkel, érzésekkel és fájdalompontokkal, és kijelöli, hol érdemes beavatkozni.
>
> ## Ellenőrző kérdések
>
> 1.  Mi a különbség a megfigyelés, a kívánság és az insight között?
> 2.  Miért kell az affinity map cetlijein jelölni a résztvevőt?
> 3.  Milyen tervezési döntést segít a célfelhasználó-leírásod, és melyik eleme feltevés még?
> 4.  Mit tanulhatsz egy ellenpéldából, például abból a résztvevőből, akinek nem volt nehéz a feladat?
>
> 
>
> Jegyzetek
>
> 
>
> **Források és továbbolvasás**
>
> - [Affinity Diagramming (Nielsen Norman Group)](https://www.nngroup.com/articles/affinity-diagram/) – angolul.
> - [Journey Mapping 101 (Nielsen Norman Group)](https://www.nngroup.com/articles/journey-mapping-101/) – angolul.
>
> **Egyszerűsítések és korlátok**
>
> - Az élelmiszer-rendelési kutatás kitalált; az öt interjú és a csoportok a módszer bemutatására szolgálnak.
> - A Mermaid `journey` diagram 1–5 közötti értékelése a tananyag egyszerűsítése az érzésgörbére.
>
> 
>
>

### Figma – FigJam: affinity map és journey map

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/02/02-04-figma-figjam-affinity-and-journey/

##### Cél

Ezen az alkalmon FigJam boardon rendezed a kutatási anyagodat: nyers jegyzetekből affinity map, abból insight, persona és user journey map lesz. A gyakorlat a 2. házi feladat boardját készíti elő.

##### Mire használjuk a FigJamet a kutatásban?

A kutatási jegyzetek rendezése közös, vizuális munka: a cetlik mozgathatók, színezhetők, összevonhatók. A FigJam ehhez ad eszközt: sablonok, színek, szavazás, szekciók. A lényeg az, hogy **minden cetli visszavezethető legyen az eredeti forrásra** (ki mondta, melyik interjúban), így az insight nem veszti el a bizonyítékot.

##### Feladat: affinity map és journey map

1.  **Hozz létre új boardot** vagy új oldalt az 1. házi board mellett („2. Kutatás”).
2.  **Importáld a jegyzeteket cetlikre.** Minden cetli egy idézet vagy megfigyelés. Írd rá a forrás jelét (R1, R2…). Használj különböző színt az idézetnek, a megfigyelésnek és a saját értelmezésednek (jelmagyarázat kell!).
3.  **Csoportosíts hallgatólagosan,** kategória nélkül: húzd egymás mellé a hasonló cetliket.
4.  **Nevezd el a csoportokat** egy-egy állítással egy szekciófejlécben. Számold meg, hány különböző résztvevő szerepel a csoportban.
5.  **Fogalmazz insightot a legerősebb két csoportra** a „megfigyelés → értelmezés → tervezési következmény” sablonnal. Az insightot külön szekcióba tedd, és kösd nyíllal a bizonyító cetlikhez.
6.  **Készíts persona-kártyát** egy szekcióban: helyzet, cél, tudás/eszköz, korlát, kockázat. Ahol feltevés, ott jelöld egy mellékelt cetlivel.
7.  **Rajzold meg a journey mapet:** építs rácsot (oszlopok: szakaszok; sorok: lépések, gondolatok, érzés, fájdalompont, lehetőség). Használhatsz táblázat-eszközt vagy szekciókat és cetliket.
8.  **Rajzolj érzésgörbét** egyszerű vonalként vagy pontok összekötésével: az érzés a kutatási idézetek alapján emelkedik és csökken.
9.  **Jelöld meg a legnagyobb fájdalompontot,** és írd mellé, melyik insighthoz kapcsolódik.
10. **Oszd meg a boardot** az oktatóval.

##### Ellenőrzőlista

- Minden insightnak van forrása a cetlik között.
- Az idézet, megfigyelés és értelmezés színnel elkülönül.
- A persona nem tartalmaz kutatás nélküli részletet jelölés nélkül.
- A journey egyetlen feladatot követ.
- Nincs a boardon azonosítható személyes adat.

##### Tippek

- Ha nem tudsz csoportosítani, kérj meg egy másik hallgatót, hogy ő csoportosítsa a cetlidet anélkül, hogy az interjúkat ismerné. Ha máshogy rakja össze, az érdekes jel.
- Ne vedd fel az összes cetlit az insightba; a cél a legfontosabbak sűrítése.

##### Tanulási források

- [Figma Learn – hivatalos súgó](https://help.figma.com/): keress rá a „FigJam” és „sections” kifejezésekre

### Házi feladat – Felhasználói kutatás, persona és user journey

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/02/02-00-homework/

Értsd meg jobban az 1. házi feladatban kijelölt célcsoport helyzetét. Készíts legalább egy rövid interjút (vagy ha az nem megoldható, megfigyelést vagy kérdőívet); ha interjút vezetsz, a múltbeli viselkedésről és konkrét tapasztalatokról kérdezz, ne az ötleted tetszéséről. A kutatás eredményét FigJamben rendezd, és a végén foglald össze persona és user journey formájában.

##### Leadandó

- megosztható FigJam-link;
- egyoldalas kutatási terv: milyen tervezési döntéshez kell tudás, kutatási kérdések, módszer, résztvevő leírása, adatkezelés;
- az interjú (vagy kérdőív/megfigyelés) összefoglalója: az alany anonimizált, releváns háttere, a kérdések, a fontos válaszok és a levont tanulságok;
- nyers jegyzetek csoportosítva (affinity map), megjelölve, melyik idézet, megfigyelés és értelmezés;
- legalább két, a tervezést befolyásoló insight a „megfigyelés → értelmezés → tervezési következmény” szerkezetben;
- egy kutatás-alapú persona, amely a feladat szempontjából írja le a helyzetet, célt, tudást, korlátot és kockázatot;
- egy egyszerű user journey map egy konkrét feladatról: lépések, érzések, fájdalompontok és javítási lehetőségek.

##### Értékelési szempontok

- A kutatási kérdés nyitott, nem sugalmazó, és tervezési döntéshez kötődik.
- A jegyzetben elkülönül az idézet, a megfigyelés és az értelmezés.
- Az insight bizonyítékra épül, nem puszta kívánság.
- A persona a kutatásból következik, nem találtad ki; ahol feltevés, ott jelölve van.
- A journey egyetlen, jól körülhatárolt feladatot követ végig.
- A kutatási jegyzetekben nincs személyes vagy érzékeny adat.

---

## 3. fejezet — Használhatóság és akadálymentesség

### Használhatóság és akadálymentesség

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/03/03-00-overview/

Érthető, hibabíró és inkluzív felületek tervezése: a fő feladat akkor jó, ha eltérő helyzetben és képességekkel is végigvihető. A fejezet a használhatósági alapelveket (Nielsen heurisztikái), a WCAG szempontjait és a visszajelzések, hibák és állapotok szerepét kapcsolja össze, majd megmutatja, mikor válik a felhasználó terelése manipulációvá. A gyakorlati lecke megmutatja, hogyan készíthető egy rövid, annotált használhatósági és akadálymentességi audit.

- [Használhatósági alapelvek](https://pte-mik.github.io/info/ux-ui-hu/content/03/03-01-usability-principles/)
- [Inkluzív tervezés és WCAG](https://pte-mik.github.io/info/ux-ui-hu/content/03/03-02-inclusive-design-and-wcag/)
- [Hibák, visszajelzés és állapotok](https://pte-mik.github.io/info/ux-ui-hu/content/03/03-03-feedback-errors-and-states/)
- [Megtévesztő minták és tervezési etika](https://pte-mik.github.io/info/ux-ui-hu/content/03/03-04-deceptive-patterns-and-ethics/)
- [Figma – Annotált használhatósági audit](https://pte-mik.github.io/info/ux-ui-hu/content/03/03-05-figma-accessibility-audit/)

### Használhatósági alapelvek

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/03/03-01-usability-principles/

##### Célok

A lecke végére érted, hogy a használhatóság nem azonos a gyors kattintással vagy a látványossággal. Fel tudod ismerni egy feladatfolyamban az állapotláthatóság, a következetesség, a hibamegelőzés és a felhasználó nyelvének problémáit, ismersz néhány, a tervezésben gyakran hivatkozott pszichológiai törvényszerűséget, és ezekre indokolt javítási irányt tudsz megfogalmazni.

##### Miért kellenek alapelvek?

Kutatás nélkül sem vagyunk teljesen vakok: a használhatósági hibák nagy része ismétlődő mintákat követ. A szakma évtizedek alatt kialakított néhány tapasztalati szabályt, amelyek segítségével gyorsan észrevehetők a tipikus problémák. Ezek nem helyettesítik a kutatást, de hasznos szemüveget adnak: ha egy képernyőt megnézünk, és tudjuk, mit keressünk, sokkal több hibát találunk.

Ez a fejezet a kettős gyémánt feltárási szakaszához tartozik (1. fejezet): az alapelvek segítségével értékeljük a meglévő megoldásokat, mielőtt sajátot terveznénk.

##### Mitől használható egy felület?

> **Megjegyzés**
>
> Kulcsgondolat

> **Megjegyzés**
>
> Egy felület akkor használható, ha a célfelhasználó a saját helyzetében eredményesen, elfogadható erőfeszítéssel és kellő biztonsággal végre tudja hajtani a feladatot. Ez több, mint az, hogy a felhasználó végül valahogy eljut a célhoz. Ha húsz perc keresés, sok visszalépés és folyamatos bizonytalanság után sikerül jegyet venni, a rendszer technikailag működött, de az élmény gyenge.
>
> A **használhatóság** (usability) az ISO 9241-11 szabvány meghatározása szerint azt fejezi ki, hogy meghatározott felhasználók egy meghatározott használati környezetben mennyire eredményesen, hatékonyan és elégedetten érhetik el meghatározott céljaikat. A három szempont:
>
> - **Eredményesség:** eléri-e a felhasználó a célt, pontosan és teljesen?
> - **Hatékonyság:** mennyi idő, lépés, erőfeszítés kell hozzá?
> - **Elégedettség:** hogyan érzi magát közben: bizonytalan vagy magabiztos, kényelmetlenül vagy jól?
>
> A meghatározásban a „meghatározott” szó háromszor szerepel, és ez a lényeg: a használhatóságot mindig adott emberre, feladatra és környezetre vizsgáljuk. Egy könyvelőprogramban a ritka, bonyolult funkció elfogadható lehet, ha szakértő használja és nagy a kockázat; egy naponta többször végzett rutinfeladatnál ugyanennyi lépés már komoly teher. Nem létezik minden helyzetben „egyszerű” felület: a kérdés az, hogy a feladat, az ember és a következmény arányában érthető-e.
>
> ## Nielsen tíz heurisztikája
>
> A leghíresebb használhatósági szabályrendszer Jakob Nielsen tíz heurisztikája. A **heurisztika** itt tapasztalati ökölszabály: nem törvény, hanem kérdés, amelyet minden képernyőnél feltehetsz. A táblázat röviden bemutatja mindegyiket, egy-egy jellemző példával.
>
> | \# | Heurisztika | Mit jelent? | Példa |
> |----|----|----|----|
> | 1 | Rendszerállapot láthatósága | A felhasználó tudja, mi történik | A fájlfeltöltés mutatja, hány százalékon tart, és mikor készült el |
> | 2 | Egyezés a valós világgal | A felhasználó nyelvén szól | A banki alkalmazás „Utalás”-t ír, nem „Tranzakció indítása (SEPA CT)”-t |
> | 3 | Felhasználói kontroll és szabadság | Van visszaút, visszavonás | Az elküldött e-mail néhány másodpercig visszavonható |
> | 4 | Következetesség és szabványok | Azonos dolog azonosan viselkedik | A webáruház minden termékkártyáján ugyanott van az ár |
> | 5 | Hibamegelőzés | A hiba esélyét csökkenti | A repülőjegy-foglaló nem engedi, hogy a visszaút az odaút előtt legyen |
> | 6 | Felismerés a felidézés helyett | Ne kelljen megjegyezni | A kiválasztott szűrők láthatók a találati lista fölött |
> | 7 | Rugalmasság és hatékonyság | Kezdőnek és gyakorlottnak is jó | A szövegszerkesztő menüből és billentyűparanccsal is menti a fájlt |
> | 8 | Esztétikus és minimalista kialakítás | Csak a szükséges információ | A pénztároldalon nincs ajánlósáv és hírlevél-reklám |
> | 9 | Hibák felismerése és javítása | Érthető hibaüzenet, javítási út | „A kártyát a bank elutasította. Nem terheltünk meg semmit. Próbálj másik kártyát.” |
> | 10 | Súgó és dokumentáció | Elérhető, rövid, feladatra szabott | Rövid magyarázat az adóbevallás egy mezője mellett, nem egy 40 oldalas PDF |
>
> Nézzük meg közelebbről azokat, amelyekre a következő leckék is építenek.
>
> ### A rendszer állapota legyen látható
>
> Az **állapotláthatóság** annak jelzése, hogy a rendszer mit csinál és milyen eredményre jutott. Mentés után ne maradjon néma a rendszer; betöltéskor ne úgy tűnjön, mintha a gomb nem reagált volna; hosszabb folyamatnál legyen érzékelhető az előrehaladás. Az állapotjelzés különösen fontos, amikor a felhasználó időt, pénzt vagy személyes adatot kockáztat.
>
> Egy foglalás elküldése után a „Sikeres” üzenet kevés, ha nem mondja el, mi lett sikeres. Erősebb visszajelzés: „A foglalásod létrejött: csütörtök, 19:30, 2 fő. Visszaigazolást küldtünk erre az e-mail-címre. Lemondani legkésőbb 24 órával előtte lehet.” Ez nem díszítés, hanem a feladat lezárása.
>
> ### A felhasználó nyelve és mentális modellje
>
> A **mentális modell** a felhasználó elképzelése arról, hogyan működik a rendszer. A rendszer belső kategóriái gyakran nem egyeznek a felhasználó fejében lévő fogalmakkal. Egy bank oldalán a „bankkártya letiltása” hivatalosan pontos lehet, de aki most vette észre, hogy nincs meg a kártyája, lehet, hogy az „elveszett a kártyám” kifejezést keresi. A megfelelő címke nem leegyszerűsítés, hanem kapcsolat a felhasználó célja és a rendszer működése között.
>
> Ezért ne csak azt kérdezd, helyes-e a szöveg. Azt is kérdezd, mit vár az ember egy címkére kattintva, és honnan tudja, hogy jó helyen jár. A metaforákkal is óvatosan kell bánni: az ikon vagy elnevezés csak akkor gyorsít, ha közös jelentésre épül. Az 5. fejezetben látni fogjuk, hogyan lehet a mentális modellt módszeresen feltárni.
>
> ### Következetesség, szabadság és hibamegelőzés
>
> Az azonos szerepű elemek viselkedjenek hasonlóan. Ha egy kék, aláhúzott szöveg mindenhol link, ne legyen egyetlen helyen csak dekoráció. Ha a vissza nyíl egy lépést visz vissza, ne törölje közben a kitöltött adatot. A következetesség csökkenti a tanulási terhet, mert a felhasználó a korábbi tapasztalatát alkalmazhatja. Elsősorban azonos *jelentést és viselkedést* jelent, nem azonos kinézetet.
>
> A **hibamegelőzés** a hibás művelet lehetőségének vagy következményének csökkentése. A felhasználói szabadság azt jelenti, hogy van biztonságos visszaút: visszavonás, szerkesztés, mentett piszkozat vagy egyértelmű kilépés. Ez nem mindig lehetséges (egy azonnali banki átutalás nem vonható vissza), de éppen ezért a rendszernek a művelet *előtt* kell megelőznie a hibát. Jó hibamegelőzés lehet az értelmes alapérték, a nem lehetséges opció elrejtése vagy magyarázott tiltása, illetve a kritikus adatok összefoglalása a beküldés előtt („Utalás 250 dollár, Bill Turner részére. Ellenőrizd a számlaszámot.”).
>
> ### Felismerés előnyben a felidézéssel szemben
>
> Az emberi munkamemória korlátozott: egyszerre csak kevés új információt tudunk fejben tartani. Ne várd el, hogy a felhasználó egy előző képernyőről megjegyezzen azonosítót, szabályt vagy összeget. A releváns információ legyen ott a döntés helyén. Ez nem azt jelenti, hogy minden képernyőre minden adatot ki kell írni; a feladat szempontjából szükséges részletet kell elérhetővé tenni, világos csoportosításban.
>
> ## Néhány pszichológiai törvényszerűség
>
> A heurisztikák mellett a tervezők gyakran hivatkoznak néhány, a pszichológiai kutatásokból származó törvényszerűségre. Ezek nem pontos képletek egy felülethez, hanem irányok, amelyek megmagyarázzák, *miért* működnek a heurisztikák.
>
> - **Jakob törvénye:** a felhasználók idejük nagy részét *más* oldalakon töltik, ezért azt várják, hogy a tiéd is úgy működjön, mint azok. A megszokott minták (a kosár ikonja jobb felül, a logó a kezdőlapra visz) ezért gyorsítanak.
> - **Fitts törvénye:** egy célpont eléréséhez szükséges idő a távolságtól és a célpont méretétől függ. A gyakran használt, fontos gomb legyen nagy és könnyen elérhető; a veszélyes művelet (például a „Fiók törlése”) ne kerüljön közvetlenül a gyakori mellé.
> - **Hick törvénye:** minél több egyenrangú lehetőség közül kell választani, annál tovább tart a döntés. Ezért érdemes a választásokat csoportosítani, és a ritkábbakat egy második szintre tenni.
> - **Kognitív terhelés:** az a szellemi erőfeszítés, amelyet a felület megértése és használata igényel. Egy része elkerülhetetlen (maga a feladat bonyolult), más része a rossz tervezésből fakad (felesleges elemek, következetlen jelölés, emlékezetre építés). A tervező az utóbbit csökkentheti.
>
> ## Heurisztikus értékelés: hogyan használd?
>
> A **heurisztikus értékelés** olyan vizsgálat, amelyben egy vagy több szakember a heurisztikák alapján végigmegy a felületen, és listázza a problémákat. Gyors és olcsó, de nem helyettesíti a felhasználókkal végzett tesztet: a szakember is tévedhet, és más szemmel nézi, mint a célfelhasználó. Nielsen azt javasolja, hogy több értékelő dolgozzon egymástól függetlenül, mert egy ember a problémáknak csak egy részét veszi észre. A 3. házi feladatban egy rövid heurisztikus értékelést végzel.
>
> Hasznos lépések:
>
> 1.  Válassz egy konkrét feladatot (például „termék megrendelése”).
> 2.  Menj végig a lépésein, és minden képernyőnél kérdezd meg: melyik heurisztikát sérti vagy teljesíti?
> 3.  A leletet írd le megfigyelésként („A rendelés elküldése után nem jelenik meg visszaigazolás”), majd rendeld hozzá a heurisztikát (1. – állapotláthatóság).
> 4.  Értékeld a súlyosságot (a súlyossági skálát a 8. fejezetben részletezzük).
> 5.  Javasolj javítási irányt, nem kész megoldást.
>
> ## Példa: elutasított kártyás fizetés egy webáruházban
>
> Egy webáruház pénztárában a vásárló megadja a kártyaadatait, és a „Fizetés” gomb megnyomása után ennyit lát: „Sikertelen tranzakció.” A használhatósági probléma nem kizárólag a szöveg rövidsége. A vásárló nem tudja, terhelték-e a kártyáját, megmaradt-e a kosár tartalma, újra próbálhat-e fizetni, és ha igen, hogyan. Sokan ilyenkor újra próbálkoznak, és ha az első tranzakció mégis átment, kétszer fizetnek; mások felhívják a bankjukat vagy elhagyják a vásárlást.
>
> Heurisztikák szerint a lelet három pontot sért:
>
> - 1.  állapotláthatóság: nem derül ki, mi lett a fizetéssel;
> - 9.  hibák felismerése és javítása: nincs ok és javítási út;
> - 3.  kontroll és szabadság: nem világos, hogyan lehet biztonságosan újrakezdeni.
>
> A javítási iránynak a bizonytalanságot kell kezelnie: egyértelmű státusz („Nem terheltünk meg semmit”), megőrzött kosár, a következő lépés („Próbáld újra, vagy válassz másik fizetési módot”), és ha a bank konkrét okot ad (például lejárt kártya), annak közérthető megnevezése. A hibaüzenet így a folyamat része lesz, nem a folyamat vége.
>
> ## Gyakori tévhitek
>
> | Állítás | Pontosítás |
> |----|----|
> | „A kevesebb elem mindig egyszerűbb.” | Ha a szükséges információ hiányzik, a felhasználó külső kereséssel vagy találgatással pótolja; ez összességében bonyolultabb. |
> | „A felhasználó hibázott, ezért elég jelezni.” | A rendszer feladata, hogy a hiba esélyét, következményét és javítási költségét csökkentse. |
> | „A következetesség egyformán kinéző komponenseket jelent.” | Elsősorban azonos jelentést és viselkedést jelent. |
> | „A heurisztikák fölöslegessé teszik a tesztelést.” | A heurisztikus értékelés gyors előszűrés; a valódi elakadásokat csak a felhasználókkal végzett teszt mutatja meg. |
>
> ## Röviden
>
> - A használhatóság adott felhasználóra, célra és környezetre vonatkozik: eredményesség, hatékonyság, elégedettség.
> - A tíz heurisztika ökölszabály-kérdések sora; a pszichológiai törvényszerűségek (Jakob, Fitts, Hick, kognitív terhelés) megmagyarázzák, miért működnek.
> - A heurisztikus értékelés gyors előszűrés, nem a felhasználói tesztelés helyettesítője.
>
> ## Ellenőrző kérdések
>
> 1.  Miért szerepel a használhatóság meghatározásában háromszor a „meghatározott” szó, és mi következik ebből a tervezésre?
> 2.  Hol kell a projektedben állapot-visszajelzést adni, és mit kell az üzenetnek tartalmaznia?
> 3.  Hogyan magyarázza Fitts törvénye, hova ne tegyünk egy veszélyes műveletet?
> 4.  Miért nem helyettesíti a heurisztikus értékelés a felhasználókkal végzett tesztet?
>
> 
>
> Jegyzetek
>
> 
>
> **Források**
>
> - A használhatóság meghatározása: ISO 9241-11:2018, *Ergonomics of human-system interaction – Part 11: Usability: Definitions and concepts* ([ISO](https://www.iso.org/standard/63500.html)). A magyar megfogalmazás a tananyag fordítása.
> - Jakob Nielsen: [10 Usability Heuristics for User Interface Design (Nielsen Norman Group)](https://www.nngroup.com/articles/ten-usability-heuristics/), angolul; a heurisztikák magyar elnevezése a tananyag fordítása.
> - A törvényszerűségek közérthető gyűjteménye: Jon Yablonski, [Laws of UX](https://lawsofux.com/), angolul.
>
> **Egyszerűsítések és korlátok**
>
> - Fitts és Hick törvénye eredetileg pontos matematikai összefüggés; a lecke csak a tervezési következményüket mutatja be.
>
> 
>
>

### Inkluzív tervezés és WCAG

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/03/03-02-inclusive-design-and-wcag/

##### Célok

A lecke végére érted, hogy az akadálymentesség nem különleges felhasználók utólagos kedvezménye, hanem a jó digitális szolgáltatás alapfeltétele. Ismered a WCAG négy alapelvét (POUR), fel tudod ismerni az alapvető kockázatokat a szín, a kontraszt, a billentyűzet, a szöveg és a visszajelzés területén, és tudod, milyen jogszabályok írják elő az akadálymentességet.

##### Miért nem „extra” az akadálymentesség?

Sokan úgy gondolnak az akadálymentességre, mint egy külön funkcióra, amelyet a végén, ha marad idő, hozzá lehet tenni. Ez három okból hibás.

Először: nagyon sok ember érintett. A tartósan látássérült felhasználó mellett ott van az is, akinek egyik keze nincs szabadon, akinek a képernyőjét elnyeli a napfény, akinek a szeme fáradt, vagy aki másodnyelven olvas. Másodszor: az akadálymentesség utólagos hozzáadása sokkal drágább, mint az eleve helyes építés. Aki a kezdetektől akadálymentesen tervez, kevesebbet javít. Harmadszor: egyre több szolgáltatásnál jogi kötelezettség is, ahogy a lecke végén látni fogjuk.

##### Kinek tervezünk?

> **Megjegyzés**
>
> Kulcsgondolat

> **Megjegyzés**
>
> Az akadály lehet tartós, átmeneti vagy helyzeti. Képernyőolvasót használhat vak vagy gyengénlátó ember; ideiglenesen csak billentyűzettel dolgozhat valaki kézsérülés után; feliratot kérhet egy utas a zajos vonaton; nagyobb betűméretre lehet szüksége valakinek erős napsütésben vagy fáradt szemmel. A felhasználói képességek és körülmények nem kivételek, hanem a valós használat részei.
>
> Az **akadálymentesség** (accessibility, gyakran a11y rövidítéssel) annak biztosítása, hogy a tartalom eltérő képességekkel és segítő technológiákkal is használható legyen. **Segítő technológia** például a képernyőolvasó, amely felolvassa a képernyő tartalmát, a nagyító, a hangvezérlés vagy a speciális billentyűzet. Az **inkluzív tervezés** ennél tágabb szemlélet: nem azt kérdezi, hogyan készítsünk külön verziót valakinek, hanem azt, hogy **ki maradhat ki a jelenlegi döntésből**.
>
> A Microsoft inkluzív tervezési anyagainak közismert szemléltetése szerint ugyanaz a korlát lehet tartós (egy kar hiánya), átmeneti (eltört kar) és helyzeti (kisgyerek a karban). Ha az egyik helyzetre jól tervezünk, a másik kettőnek is jó lesz.
>
> ## A WCAG POUR szemlélete
>
> A **WCAG** (Web Content Accessibility Guidelines, vagyis webtartalom-akadálymentességi irányelvek) a webtartalom akadálymentességére vonatkozó nemzetközi irányelv-rendszer, amelyet a W3C (World Wide Web Consortium) ad ki. A legtöbb jogi és szakmai elvárás hivatkozási alapja. Négy alapelve a **POUR**: Perceivable, Operable, Understandable, Robust, vagyis észlelhető, működtethető, érthető és robusztus.
>
> **Észlelhető (perceivable):** az információ valamilyen módon felvehető.
>
> - A képhez értelmes alternatív szöveg kell (a képet nem látó felhasználónak és a képernyőolvasónak), a videóhoz felirat vagy leirat.
> - A csak színnel jelzett állapothoz további jelzés szükséges.
> - A szövegnek kontrasztosnak és nagyíthatónak kell maradnia.
>
> **Működtethető (operable):** minden lényeges funkció kezelhető.
>
> - Nem feltételezhetünk egeret, érintést vagy gyors reakciót.
> - A fókusz legyen látható, a billentyűzetes sorrend logikus.
> - A mozgás vagy az időkorlát ne akadályozza a feladatot; legyen elég nagy az érintési felület.
>
> **Érthető (understandable):** a szöveg, a viselkedés és a hibaüzenet világos.
>
> - A „Hibás adat” nem elég; „Az e-mail-címből hiányzik a @ jel” segít javítani.
> - A váratlan állapotváltozás és a következetlen elnevezés is érthetőségi probléma.
>
> **Robusztus (robust):** a felület szabványos, különféle böngészőkben és segítő technológiákkal is értelmezhető szerkezetre épül. A szemantikus elemek (valódi gomb, valódi lista, valódi címsor) és a helyesen használt címkék ezért fontosak. Az **ARIA** (Accessible Rich Internet Applications) kiegészítő jelölőrendszer, amely a komplex elemek szerepét közli a segítő technológiával; első választás mégis a megfelelő natív elem. Tervezőként ezt úgy tudod támogatni, hogy a terven egyértelmű, mi gomb, mi link és mi címsor, és ezt az átadáskor (9. fejezet) jelölöd.
>
> ## Megfelelőségi szintek
>
> A WCAG három szinten (A, AA, AAA) fogalmaz meg követelményeket, ezeket **sikerkritériumoknak** nevezi, és számmal azonosítja (például 1.4.3 a szöveg kontrasztja). Az **AA** szint az, amelyet a legtöbb jogszabály és szolgáltatás célként kitűz; a tananyag is erre vonatkozik. Az **A** a legalapvetőbb, az **AAA** a legszigorúbb, de nem minden tartalomra teljesíthető. A jelenlegi, széles körben hivatkozott változat a WCAG 2.2.
>
> ## Kontraszt, szín és jelzés
>
> A **kontrasztarány** az előtér és a háttér fényességkülönbségének mérőszáma, 1 : 1 (azonos szín) és 21 : 1 (fekete a fehéren) között. Az AA szint főbb elvárásai:
>
> | Elem                                             | Minimális kontrasztarány |
> |--------------------------------------------------|--------------------------|
> | Normál méretű szöveg                             | 4,5 : 1                  |
> | Nagy szöveg (kb. 24 px, vagy kb. 19 px félkövér) | 3 : 1                    |
> | Felületi elemek határa, ikonok, fókuszjelzés     | 3 : 1                    |
>
> Ezek nem dekorációs szabályok. Rossz kijelzőn, napfényben vagy fáradt szemmel a gyenge kontraszt mindenkinek problémát okozhat. A kontrasztot eszközzel mérheted (a Figmához is vannak bővítmények, és böngészős ellenőrzők is), de a döntés a tiéd.
>
> A szín legyen **kiegészítő jelzés, ne az egyetlen.** Hibás, ha egy űrlapmező csak piros keretet kap. Jobb, ha a kerethez szöveges hibaüzenet, ikon és programozott kapcsolat is tartozik. Grafikonon a színek mellett felirat, minta vagy közvetlen címke segíthet. A színtévesztők (a férfiak nagyjából 8%-a) számára a piros–zöld különbségtétel megbízhatatlan.
>
> ## Billentyűzet és fókusz
>
> A **fókusz** a billentyűzet által éppen vezérelt interaktív elem állapota. Egy gyors kézi ellenőrzéshez tedd félre az egeret, és a Tab billentyűvel járd végig a felületet. Kérdések:
>
> - Látszik-e mindig, hol jársz? (Látható fókuszjelzés.)
> - Logikus-e a sorrend, amelyben haladsz?
> - Elérhető-e a menü, az űrlap és a bezárás?
> - Nem ragadsz-e be egy elembe?
>
> Felugró ablaknál a fókusznak az ablakba kell kerülnie, a háttér elemei nem maradhatnak véletlenül bejárhatók, bezáráskor pedig ésszerű helyre kell visszatérnie. A fókusz jelzését más elem, például egy rögzített fejléc, ne takarja el.
>
> ## Érintési felület és szöveg
>
> Mobilon az ujjal kezelt elemek méretére külön szabály vonatkozik: a WCAG 2.2 AA szint legalább 24 × 24 CSS pixel méretet vár az érintési célfelületektől (néhány kivétellel), de a kényelmes méret általában ennél nagyobb; a platformok irányelvei jellemzően 44–48 pontot javasolnak. Szöveg esetén fontos, hogy 200%-os nagyításnál se vesszen el tartalom és funkció; ez a reszponzív tervezésnek is feltétele (6. fejezet).
>
> ## A jogi keret röviden
>
> Az Európai Unióban két irányelv a legfontosabb. A közszféra webhelyeiről szóló **(EU) 2016/2102 irányelv** a közintézmények (minisztériumok, önkormányzatok, állami egyetemek) webhelyeire és mobilalkalmazásaira ír elő akadálymentességet; Magyarországon a 2018. évi LXXV. törvény ültette át. Az **európai akadálymentességi intézkedéscsomag** (European Accessibility Act, (EU) 2019/882 irányelv) 2025. június 28. óta egyes magánszolgáltatásokra is kiterjed, például az elektronikus kereskedelemre, a banki szolgáltatásokra, az e-könyvekre és a személyszállítási szolgáltatások egyes digitális felületeire. A követelmények a gyakorlatban az EN 301 549 európai szabványra hivatkoznak, amely a webes tartalmaknál a WCAG AA szintjére épül.
>
> Egy webáruház vagy egy banki alkalmazás tehát ma jó eséllyel jogilag is köteles akadálymentes lenni. A pontos kötelezettség a szolgáltatás jellegétől és a szolgáltatótól függ (a mikrovállalkozásokra például enyhébb szabályok vonatkozhatnak), ezért konkrét esetben mindig a hatályos jogszabályt kell megnézni.
>
> ## Példa: egy hírportál cikkoldala
>
> Egy hírportál cikkoldalán a következő problémákat találjuk:
>
> - a cikk szövege halványszürke (`#999999`) fehér háttéren, kontrasztja kb. 2,8 : 1 (észlelhetőség, 1.4.3);
> - a cikk elején automatikusan induló videó felirat nélkül szól (észlelhetőség);
> - a fotóknak nincs alternatív szövegük, a képernyőolvasó a fájlnevet olvassa fel: „IMG_4021.jpg” (észlelhetőség);
> - a süti-hozzájárulási sáv Tab-bal nem érhető el, de amíg nincs elfogadva, az oldal többi része sem (működtethetőség);
> - a „Tovább olvasom” linkből egy oldalon tizenkettő van, mind ugyanazzal a szöveggel, így a képernyőolvasó linklistájában nem lehet megkülönböztetni őket (érthetőség).
>
> Inkluzívabb változatban a szöveg kontrasztja legalább 4,5 : 1; a videó nem indul automatikusan, és van felirata; a fotók alternatív szövege a kép tartalmát a cikk szempontjából írja le („A miniszter a parlament előtt nyilatkozik”); a hozzájárulási sáv billentyűzettel kezelhető; a linkek szövege megmondja, hova visznek („Tovább a választási eredményekről”). Nem külön oldalt készítettünk egy csoportnak: ugyanazt a feladatot tettük érthetőbbé mindenki számára. A felirat például a zajos villamoson utazó olvasónak is jól jön.
>
> ## Gyakori tévhitek
>
> | Állítás | Pontosítás |
> |----|----|
> | „Az automatikus ellenőrző mindent megtalál.” | Egy eszköz jelezhet hiányzó címkét vagy kontrasztot, de nem tudja megítélni, hogy az alternatív szöveg vagy a feladatfolyam értelmes-e. |
> | „Az ARIA megoldja a szemantikát.” | Az ARIA kiegészítő eszköz; első választás a megfelelő natív elem. |
> | „Az akadálymentesség korlátozza a kreativitást.” | Inkább olyan keretet ad, amelyben a látvány egyben érthető és kezelhető marad. |
> | „Az akadálymentesség csak a látássérültekről szól.” | Mozgáskorlátozott, hallássérült, kognitív különbségekkel élő és helyzetileg korlátozott felhasználókat is érint. |
>
> ## Röviden
>
> - Az akadály lehet tartós, átmeneti vagy helyzeti; az inkluzív tervezés azt kérdezi, ki marad ki a döntésből.
> - A WCAG négy alapelve az észlelhető, működtethető, érthető, robusztus (POUR); a cél az AA szint, például 4,5 : 1 kontraszt a normál szövegnél, és a szín sosem az egyetlen jelzés.
> - Az akadálymentesség a közszférában és 2025 óta számos magánszolgáltatásnál jogi kötelezettség; a kézi ellenőrzés (Tab, nagyítás) nélkülözhetetlen.
>
> ## Ellenőrző kérdések
>
> 1.  Mit jelent a POUR négy betűje, és melyikhez tartozik a billentyűzetes használat?
> 2.  Miért nem elég csak színnel jelölni egy hibát?
> 3.  Mit figyelnél egy oldal Tab-billentyűvel történő bejárásakor?
> 4.  Melyik információ jelenik meg a projektedben kizárólag vizuálisan, és hogyan tennéd mindenki számára elérhetővé?
>
> 
>
> Jegyzetek
>
> 
>
> **Források**
>
> - [WCAG 2.2 gyorsreferencia (W3C)](https://www.w3.org/WAI/WCAG22/quickref/) – a követelmények szűrhető listája, angolul. A kontrasztarányok és a méretküszöbök a WCAG 2.2 szövegéből származnak.
> - [Inclusive Design (Microsoft)](https://inclusive.microsoft.design/) – a tartós, átmeneti és helyzeti korlát szemléltetése, angolul.
> - [2018. évi LXXV. törvény (Nemzeti Jogszabálytár)](https://njt.jog.gov.hu/jogszabaly/2018-75-00-00) – a közszférabeli szervezetek honlapjainak és mobilalkalmazásainak akadálymentesítéséről.
>
> **Egyszerűsítések és korlátok**
>
> - A jogi keret leírása áttekintés, nem jogi tanácsadás; a jogszabályok és a hatályuk változhatnak.
> - A hírportál példája kitalált; a `#999999` kontrasztértéke fehér háttéren a WCAG képletével számolva kb. 2,85 : 1.
>
> 
>
>

### Hibák, visszajelzés és állapotok

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/03/03-03-feedback-errors-and-states/

##### Célok

A lecke végére egy fő feladat állapotait (normál, betöltő, üres, hiba-, siker- és tiltott állapot) meg tudod tervezni. Érted, hogy a hibaüzenet nem technikai napló, hanem a felhasználó következő döntését segítő tartalom, és állapotdiagramon végig tudod gondolni egy művelet összes kimenetét.

##### Miért nem elég az „ideális út”?

Egy tervezési munka legkönnyebb része az, amikor mindenki tudja a dolgát, és minden működik. A legtöbb valódi bizonytalanság viszont a nem ideális pillanatokban keletkezik: amikor lassú a hálózat, elfogyott a készlet, hibás adatot írtak be, vagy az eredmény üres. Ha a tervben ezek nem szerepelnek, akkor a fejlesztő vagy a felhasználó talál ki valamit, és az ritkán lesz jó.

A tervező egyik legfontosabb feladata, hogy ezeket előre végiggondolja. Ez nem pesszimizmus: a felhasználó bizalma éppen azokban a pillanatokban dől el, amikor valami nem úgy megy, ahogy várta.

##### Nem csak a „normál” képernyő létezik

> **Megjegyzés**
>
> Kulcsgondolat

> **Megjegyzés**
>
> Sok terv csak azt az ideális pillanatot mutatja, amikor minden adat elérhető, és a felhasználó helyesen cselekszik. A valós használatban azonban lehet lassú hálózat, elfogyott készlet, hibás adat, üres keresési eredmény, lejárt bejelentkezés vagy megszakított fizetés. Ezek nem különleges helyzetek; a rendszer minősége gyakran itt válik láthatóvá.
>
> Minden fő képernyőhöz gondold végig legalább az alábbi **UI-állapotokat**. Az UI-állapot a felület egy adott pillanatbeli megjelenése és viselkedése.
>
> | Állapot | Mikor áll elő? | Mit kell megmondani? |
> |----|----|----|
> | **Normál** | Minden adat elérhető | A fő információt és a fő műveletet |
> | **Betöltő** | Folyamatban van valami | Hogy a rendszer dolgozik, és (ha lehet) meddig |
> | **Üres** | Nincs még tartalom, vagy a szűrő nem ad találatot | Miért üres, és mi a következő lépés |
> | **Hiba** | A művelet nem sikerült | Mi történt, mi maradt meg, mit tegyen a felhasználó |
> | **Siker** | A művelet sikerült | Mi lett meg, és mi a következő lépés |
> | **Tiltott** | A művelet most nem elérhető | Miért, és mi kell hozzá |
>
> A pusztán szürke, tiltott gomb nem feltétlenül érthető, különösen akkor, ha a felhasználó nem látja, milyen feltétel hiányzik. Egy „Tovább” gomb, amely addig tiltott, amíg az összes kötelező mező nincs kitöltve, sokszor rosszabb, mint egy aktív gomb, amely megnyomásra megmondja, mi hiányzik.
>
> ## Betöltés és várakozás
>
> A **betöltő állapot** a folyamatban lévő műveletet jelző felületi állapot. A várakozás akkor bizonytalanító, ha a felhasználó nem tudja, történt-e valami, mennyi időre számíthat, vagy szabad-e újra próbálkoznia.
>
> Rövid várakozásnál elég lehet az azonnali vizuális visszajelzés, például a gomb betöltő állapota. Hosszabb folyamatnál a rendszernek meg kell mondania, min dolgozik („3 fájlból 2 feltöltve”), és lehetőség szerint meg kell tartania a már bevitt adatot. Ha a tartalom szerkezete előre ismert, a **vázszerkezet** (skeleton screen) is jó megoldás: a végleges elrendezés szürke sávjai jelennek meg, így a felhasználó már látja, mire számíthat. Kerüld a megtévesztő előrehaladást: ne mutass 90%-on megálló sávot, ha nincs valós kapcsolat a folyamat állapotával.
>
> ## Üres állapot
>
> Az **üres állapot** olyan állapot, amikor még nincs, vagy a szűrés miatt nincs megjeleníthető tartalom. Az üres lista nem egyenlő a hibával. Lehet, hogy egy új fiókban még nincs mentett dokumentum, vagy a szűrés nem ad találatot. A jó üres állapot megnevezi a helyzetet, röviden elmondja az okát, és felkínál egy következő lépést. A „Még nincs feltöltött fájlod. Húzz ide egy fájlt, vagy válaszd ki a gépedről.” sokkal hasznosabb, mint egy üres fehér terület vagy a „Nincs adat” rendszerüzenet.
>
> ## Hibaüzenet mint segítség
>
> A **hibaállapot** a feladat sikeres folytatását akadályozó vagy bizonytalanná tevő helyzet kommunikációja. Egy jó hibaüzenet három kérdésre válaszol:
>
> 1.  **Mi történt?** Érthetően, felhasználói nyelven.
> 2.  **Mi a következmény?** Mi veszett el, és mi maradt meg.
> 3.  **Mit tehet most a felhasználó?** Konkrét következő lépés.
>
> | Gyenge | Jobb |
> |----|----|
> | „Hiba történt (500).” | „Nem sikerült menteni. A módosításaid nem vesztek el; próbáld újra pár perc múlva.” |
> | „Érvénytelen bemenet.” | „Az irányítószám négy számjegyből áll.” |
> | „A fájl túl nagy.” | „A fájl 32 MB, legfeljebb 25 MB tölthető fel. Tömörítsd, vagy oszd két részre.” |
>
> A szövegnek nem kell feltárnia a belső hibakódot, de ha az ügyfélszolgálatnak szüksége van rá, külön, másolható formában megjeleníthető.
>
> **Űrlapnál** a hiba legyen a mezőhöz kötve, hosszabb űrlapnál a beküldés után összefoglalva is. Ne csak azt írd, hogy „kötelező mező”, hanem nevezd meg a hiányzó adatot és a várt formátumot. A hiba maradjon észlelhető szín nélkül is (lásd az előző leckét).
>
> Hasznos különbség a **megelőző** és a **javító** hibakezelés között. A megelőző hibakezelés még a hiba előtt segít: a mező mellett látszik a várt formátum, vagy a mező elhagyásakor jelez, ha az érték rossz. Fontos, hogy ne jelezzen hibát gépelés közben, már az első karakternél: ez idegesítő, és megzavarja a kitöltést. A javító hibakezelés a beküldés után mondja meg, mit kell másképp csinálni.
>
> ## Siker és következő lépés
>
> A **sikerállapot** a művelet eredményét és lehetséges következő lépéseit megmutató állapot. Lezárja a jelenlegi feladatot, de gyakran megnyitja a következőt. Egy rendelés után például a felhasználónak tudnia kell a rendelés számát, a várható kézbesítés idejét, a módosítás lehetőségét és az értesítés módját. A „Sikeres!” önmagában nem ad elég bizalmat. Ha a folyamat késleltetett feldolgozású, ne ígérj végleges eredményt: mondd ki, hogy a kérés beérkezett, és mikor várható válasz.
>
> ## Állapotdiagram: egy fájlfeltöltés élete
>
> Egy művelet állapotait jól mutatja az **állapotdiagram**: az állapotok a dobozok, a nyilak pedig az átmenetek, rajtuk az eseménnyel, amely kiváltja őket. Nézzük meg egy felhőtárhely fájlfeltöltését:
>
> ```
> stateDiagram-v2
>     [*] --> Kiválasztás
>     Kiválasztás --> Ellenőrzés: fájl kiválasztva
>     Ellenőrzés --> Hiba: túl nagy vagy rossz típus
>     Ellenőrzés --> Feltöltés: rendben
>     Feltöltés --> Hiba: megszakadt a kapcsolat
>     Feltöltés --> Siker: kész
>     Hiba --> Kiválasztás: másik fájl
>     Hiba --> Feltöltés: újrapróbálás
>     Siker --> [*]
> ```
>
> Az ábra azt mutatja, hogy egyetlen feltöltésnek két, egymástól eltérő hibája is lehet, és mindkettőhöz más kiút tartozik. A rossz fájltípusnál az újrapróbálás értelmetlen, másik fájl kell; a megszakadt kapcsolatnál viszont az újrapróbálás a jó lépés, lehetőleg onnan folytatva, ahol abbamaradt. Ha a terven csak a „Siker” képernyő szerepel, ezt a különbséget a fejlesztőre bízzuk.
>
> ## Példa: nulla találat egy webáruház keresőjében
>
> Egy ruházati webáruházban a vásárló beállítja a „női”, „M méret”, „zöld” és „100 euró alatt” szűrőket. A „Nincs találat” technikailag igaz, de nem segít. A jó állapot:
>
> - megmutatja, melyik feltétel szűkít leginkább („A »zöld« és a »100 euró alatt« együtt 0 találatot ad; »zöld« szín nélkül 14 termék felel meg”);
> - egy kattintással eltávolíthatóvá teszi az egyes szűrőket;
> - felkínál közeli alternatívát („Zöld, M méretű termékek 100–150 euró között: 6”);
> - és ha a keresett termék csak átmenetileg fogyott el, felajánlja az értesítést.
>
> A rendszer nem erőltet másik választást, és nem rejti el, hogy pontos találat nincs. Csak segít megérteni a jelenlegi eredményt, és visszavezet a feladathoz.
>
> ## Gyakori tévhitek
>
> | Állítás | Pontosítás |
> |----|----|
> | „A hibaoldal ritka, ezért nem kell tervezni.” | A ritka, de nagy következményű hibákban különösen fontos a világos kommunikáció. |
> | „A pörgő betöltésjelző elegendő visszajelzés.” | Csak akkor, ha a várakozás rövid, és a felhasználó tudja, mi változik majd. |
> | „A sikerállapot dekoráció.” | A feladat lezárásának és a következő lépés megértésének kulcsa lehet. |
> | „A hibaüzenet legyen minél rövidebb.” | Akkor jó, ha megmondja, mi történt, mi a következmény és mit tegyen a felhasználó; ehhez gyakran több szó kell. |
>
> ## Röviden
>
> - Minden fő képernyőnek legalább hat állapota van: normál, betöltő, üres, hiba, siker, tiltott; az állapotdiagram segít végiggondolni egy művelet összes kimenetét.
> - A hibaüzenet három kérdésre válaszol: mi történt, mi a következmény, mit tegyen a felhasználó; az üres állapot nem hiba, hanem következő lépést kínál.
> - A sikerállapot lezárja a feladatot, és tájékoztat a következményről.
>
> ## Ellenőrző kérdések
>
> 1.  Milyen állapotok hiányoznak a jelenlegi tervedből vagy prototípusodból?
> 2.  Miért lehet jobb egy aktív, megnyomásra magyarázó gomb, mint egy szürke, tiltott gomb?
> 3.  Hogyan segítenéd a nulla találatos keresést anélkül, hogy elrejtenéd a valóságot?
> 4.  Miért kell a fájlfeltöltés két hibájához két különböző kiutat tervezni?
>
> 
>
> Jegyzetek
>
> 
>
> **Források és továbbolvasás**
>
> - [Error-Message Guidelines (Nielsen Norman Group)](https://www.nngroup.com/articles/error-message-guidelines/) – a hibaüzenetek írásának irányelvei, angolul.
>
> **Egyszerűsítések és korlátok**
>
> - A fájlfeltöltés és a webáruház példája kitalált; az állapotdiagram egyszerűsített, a megszakítást és a visszavonást nem mutatja.
>
> 
>
>

### Megtévesztő minták és tervezési etika

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/03/03-04-deceptive-patterns-and-ethics/

##### Célok

A lecke végére fel tudod ismerni a gyakori megtévesztő mintákat (dark patterns), meg tudod különböztetni a meggyőzést a manipulációtól, ismered a velük kapcsolatos legfontosabb európai szabályokat, és egy szervezeti célt a felhasználó megtévesztése nélkül tudsz támogatni.

##### Miért tartozik ez a használhatósághoz?

Az előző leckékben azt néztük, hogyan segíti a felület a felhasználót abban, hogy elérje a *saját* célját. Ugyanazokkal az eszközökkel (hierarchia, alapértelmezés, szöveg, sorrend) a felhasználót a *szervezet* céljának irányába is lehet terelni, akár az ő kárára. Egy előre bejelölt jelölőnégyzet, egy halványszürke „Nem, köszönöm” link vagy egy visszaszámláló óra ugyanazokra a pszichológiai hatásokra épül, amelyeket a jó tervezés is használ, csak ellenkező irányban.

Ezért ez nem külön, „erkölcsi” téma, hanem a használhatóság tükörképe. Aki tudja, hogyan tesz egy felület egy döntést könnyűvé, annak azt is tudnia kell, mikor válik ez a tudás visszaéléssé. Ráadásul a tervező gyakran olyan helyzetben kapja meg a feladatot, hogy „növeljük a feliratkozások számát”, és neki kell felismernie, ha a kézenfekvő megoldás már manipuláció.

##### Meggyőzés vagy manipuláció?

> **Megjegyzés**
>
> Kulcsgondolat

> **Megjegyzés**
>
> A felület mindig befolyásolja a döntést; a semleges felület illúzió. A határ nem az, hogy befolyásol-e, hanem az, hogy a felhasználó **tájékozottan és szabadon** dönthet-e. A meggyőzés megmutatja az értéket, és a felhasználóra bízza a döntést. A manipuláció elrejti, összezavarja vagy kihasználja a figyelmetlenséget, hogy olyan döntést hozzon ki, amelyet a felhasználó tájékozottan nem hozna meg.
>
> A **megtévesztő minta** (deceptive pattern, korábbi nevén dark pattern) olyan felületi megoldás, amely a felhasználót a saját érdeke ellenére irányítja egy döntés felé: vásárlásra, feliratkozásra, adatmegosztásra vagy arra, hogy ne mondja le az előfizetését. A kifejezést Harry Brignull vezette be, és a róla szóló gyűjteménye ma is a legismertebb rendszerezés.
>
> Hasznos próba, amelyet egy tervezési döntésnél feltehetsz: **ha a felhasználó pontosan látná, mit miért terveztünk így, egyetértene-e vele?** Ha a válasz az, hogy dühös lenne, a megoldás valószínűleg manipuláció.
>
> ## Gyakori megtévesztő minták
>
> | Minta | Hogyan működik? | Példa |
> |----|----|----|
> | **Rejtett költség** | A teljes ár csak az utolsó lépésben derül ki | Fizetés előtt jelenik meg a „kezelési díj” és a szállítás |
> | **Belopakodás a kosárba** | A rendszer magától tesz valamit a kosárba | Előre bejelölt utasbiztosítás egy repülőjegy mellé |
> | **Csapda az előfizetésben** | A belépés könnyű, a kilépés nehéz | Online egy kattintással fizetsz elő, lemondani csak telefonon lehet |
> | **Megszégyenítés** | A nemet mondás bűntudatot kelt | „Nem, nem akarok spórolni” feliratú elutasító link |
> | **Hamis sürgetés** | Valótlan időnyomás | Visszaszámláló óra, amely újraindul, ha frissíted az oldalt |
> | **Hamis szűkösség** | Valótlan hiány | „Már csak 1 szoba maradt!” akkor is, ha nem igaz |
> | **Félrevezető kialakítás** | A vizuális hierarchia a nem kívánt opciót emeli ki | Nagy, színes „Összes elfogadása” és alig látható „Beállítások” |
> | **Kényszerített művelet** | A feladathoz egy nem kapcsolódó lépés kell | Csak akkor töltheted le a menetrendet, ha regisztrálsz |
> | **Zavaros megfogalmazás** | Kettős tagadás, félreérthető jelölőnégyzet | „Ne küldjenek nekem ne releváns ajánlatokat” |
>
> A minták gyakran együtt jelennek meg. Egy süti-hozzájárulási ablak egyszerre lehet félrevezető kialakítású (csak az elfogadás gomb hangsúlyos) és kényszerítő (az elutasításhoz három további képernyőn kell végigmenni).
>
> ## Miért működnek?
>
> Ezek a minták nem azért hatnak, mert a felhasználók figyelmetlenek vagy ostobák, hanem azért, mert mindannyian rövidítésekkel, gyorsan döntünk. Néhány hatás, amelyre épülnek:
>
> - **Alapértelmezés ereje:** az emberek nagy része nem változtat az előre beállított értéken. Ezért számít, hogy egy jelölőnégyzet alapból be van-e jelölve.
> - **Figyelem és hierarchia:** amit a vizuális hierarchia (6. fejezet) kiemel, azt látjuk először, és gyakran csak azt.
> - **Veszteségkerülés:** a lehetséges veszteség („lemaradsz!”) erősebben hat, mint az azonos nagyságú nyereség.
> - **Erőfeszítés:** ha egy lehetőség sok lépésbe kerül, sokan inkább lemondanak róla, még akkor is, ha szeretnék.
>
> A jó tervezés ugyanezeket a hatásokat a felhasználó javára fordítja: biztonságos alapértéket választ, a fontos információt emeli ki, és a felhasználó céljához vezető utat teszi rövidebbé.
>
> ## A jogi keret
>
> A megtévesztő minták egy része az Európai Unióban jogszabályba ütközik. A három legfontosabb szabályozási terület:
>
> - **A tisztességtelen kereskedelmi gyakorlatokról szóló irányelv** (2005/29/EK) általánosan tiltja a fogyasztó félrevezetését és az agresszív kereskedelmi gyakorlatot. A hamis szűkösség vagy a valótlan sürgetés jellemzően ide tartozik.
> - **Az általános adatvédelmi rendelet** (GDPR, (EU) 2016/679) szerint a hozzájárulásnak önkéntesnek, tájékozottnak és egyértelműnek kell lennie, az előre bejelölt jelölőnégyzet nem hozzájárulás, és a hozzájárulást ugyanolyan könnyen vissza kell tudni vonni, mint megadni. A süti- és hírlevél-hozzájárulás tervezése ezért nem csak UX-kérdés.
> - **A digitális szolgáltatásokról szóló rendelet** (Digital Services Act, (EU) 2022/2065) 25. cikke megtiltja az online platformok szolgáltatóinak, hogy felületüket úgy tervezzék, szervezzék vagy működtessék, hogy az megtévessze vagy manipulálja a felhasználókat, vagy lényegesen torzítsa vagy rontsa szabad és tájékozott döntéshozatali képességüket.
>
> A szabályozás tovább bővülhet: az Európai Bizottság egy új fogyasztóvédelmi jogszabályt készít elő (Digital Fairness Act), amely kifejezetten a manipulatív felülettervezésre és az előfizetési csapdákra is kiterjedhet. Ennek állapotát érdemes figyelni.
>
> Tervezőként nem kell jogásznak lenned, de fel kell ismerned, mikor kérj jogi véleményt, és tudnod kell, hogy a „mindenki így csinálja” nem mentesít.
>
> ## Etikus alternatívák
>
> Szinte minden megtévesztő mintának van tisztességes párja, amely ugyanazt a szervezeti célt szolgálja, csak nem a felhasználó kárára:
>
> | Megtévesztő | Tisztességes alternatíva |
> |----|----|
> | Rejtett díj az utolsó lépésben | A teljes ár már a terméklistában látszik |
> | Előre bejelölt kiegészítő szolgáltatás | A kiegészítő a releváns ponton, előnyével együtt felkínálva, bejelöletlenül |
> | Telefonos lemondás | Lemondás ugyanazon a csatornán és ugyanolyan könnyen, mint az előfizetés; legfeljebb egy rövid kérdés az okról |
> | Megszégyenítő elutasítás | Semleges „Nem, köszönöm” |
> | Hamis visszaszámláló | Valós határidő, ha van; ha nincs, nincs óra |
> | Hangsúlyos „Összes elfogadása” | Az elfogadás és az elutasítás egyforma hangsúllyal, egy lépésben |
>
> A tisztességes megoldás rövid távon néha kisebb mérőszámot hoz (kevesebb feliratkozó, kevesebb eladott kiegészítő), hosszú távon viszont kevesebb panaszt, visszatérítést, ügyfélszolgálati hívást és bizalomvesztést. Ez is érv, amelyet a megrendelővel folytatott vitában használhatsz.
>
> ## Példa: egy edzőterem online előfizetése
>
> Egy edzőteremlánc azt kéri, hogy csökkentsék a lemondások számát. Az első ötlet a csapatban: „tegyük a lemondást a fiókbeállítások negyedik szintjére, és kérjünk hozzá telefonos megerősítést”. Ez a „csapda az előfizetésben” minta: a lemondás nehézségével tartja meg a tagot, nem az értékkel. Rövid távon csökkentheti a lemondásokat, de panaszhoz, rossz értékeléshez és jogi kockázathoz vezet.
>
> A tisztességes alternatíva a célt szolgálja más eszközzel. A lemondás a fiókból két kattintással elérhető. Előtte a rendszer egy kérdést tesz fel az okról, és ha az ok kezelhető, valódi alternatívát kínál: „Ha nyáron utazol, szüneteltetheted a tagságot legfeljebb két hónapra, díj nélkül.” A szüneteltetés és a lemondás egyforma hangsúlyú gomb. Ha a tag mégis lemond, egyértelmű visszaigazolást kap az utolsó terhelés dátumával.
>
> A javaslatot a csapat egy mérhető állítással viszi a vezetés elé: a szüneteltetés lehetősége a lemondók egy részét megtartja, a panaszok száma pedig csökken. Ezt a bevezetés után az adatokból ellenőrizni kell, ahogy a 9. fejezet hipotéziseinél tanulni fogjuk.
>
> ## Gyakori tévhitek
>
> | Állítás | Pontosítás |
> |----|----|
> | „Minden befolyásolás manipuláció.” | A felület mindig befolyásol; a kérdés, hogy a felhasználó tájékozottan és szabadon dönthet-e. |
> | „Ha mindenki így csinálja, akkor elfogadható.” | Az elterjedtség nem mentesít; több minta kifejezetten jogszabályba ütközik. |
> | „A tervező csak végrehajtja, amit kérnek.” | A tervező felismerheti a kockázatot, és tisztességes alternatívát javasolhat ugyanarra a szervezeti célra. |
> | „Az etikus megoldás mindig rosszabb üzletileg.” | Rövid távon lehet kisebb a mérőszám, de a bizalom, a panaszok és a jogi kockázat hosszú távon számít. |
>
> ## Röviden
>
> - A megtévesztő minta a felhasználót a saját érdeke ellenére irányítja; a határ az, hogy dönthet-e tájékozottan és szabadon.
> - A gyakori minták (rejtett költség, előfizetési csapda, hamis sürgetés, félrevezető kialakítás) egy része az EU-ban jogszabályba ütközik (fogyasztóvédelem, GDPR, DSA).
> - Szinte minden megtévesztő mintának van tisztességes alternatívája, amely ugyanazt a szervezeti célt szolgálja.
>
> ## Ellenőrző kérdések
>
> 1.  Mi a különbség a meggyőzés és a manipuláció között? Mondj egy-egy példát.
> 2.  Miért nem hozzájárulás az előre bejelölt jelölőnégyzet?
> 3.  Melyik megtévesztő mintával találkoztál legutóbb, és milyen tisztességes alternatívát javasolnál helyette?
> 4.  Hogyan érvelnél egy megrendelőnél, aki a lemondás megnehezítését kéri?
>
> 
>
> Jegyzetek
>
> 
>
> **Források**
>
> - Harry Brignull: [Deceptive Patterns](https://www.deceptive.design/), a minták gyűjteménye és rendszerezése, angolul. A minták magyar elnevezése a tananyag fordítása.
> - [(EU) 2022/2065 rendelet, a digitális szolgáltatásokról (EUR-Lex)](https://eur-lex.europa.eu/eli/reg/2022/2065/oj), 25. cikk: az online interfész kialakítása és szervezése.
> - [(EU) 2016/679 rendelet, általános adatvédelmi rendelet (EUR-Lex)](https://eur-lex.europa.eu/eli/reg/2016/679/oj), 4. cikk 11. pont és 7. cikk: a hozzájárulás fogalma és feltételei.
> - Az Európai Adatvédelmi Testület (EDPB) 03/2022-es iránymutatása a közösségimédia-platformok megtévesztő felületi mintáiról részletes példákat ad.
>
> **Egyszerűsítések és korlátok**
>
> - A jogi rész áttekintés, nem jogi tanácsadás. A DSA 25. cikke az online platformok szolgáltatóira vonatkozik; a webáruházakra elsősorban a fogyasztóvédelmi szabályok érvényesek. A Digital Fairness Act a lecke írásakor (2026 ősz) még nem volt elfogadott jogszabály.
> - Az edzőterem példája kitalált.
>
> 
>
>

### Figma – Annotált használhatósági audit

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/03/03-05-figma-accessibility-audit/

##### Cél

Ezen az alkalmon FigJamben vagy Figmában elkészíted a 3. házi feladat auditját: képernyőképekre annotációkat helyezel, amelyek megmutatják, melyik alapelv sérül, mi a következmény, és milyen javítás lehetséges. Közben gyakorlod a Figma alapfelületét is (képek beillesztése, nagyítás, rétegek), amelyre a 6. fejezetben építünk.

##### Mire jó az annotált audit?

Egy audit eredménye akkor használható, ha a lelet **ott van, ahol a probléma**. Egy külön dokumentumban felsorolt „kontraszt alacsony a 3. oldalon” helyett a képernyőképre rajzolt jelölés és a mellé írt megjegyzés azonnal érthető. Az annotáció három összetevőből áll: **hol** (jelölés a képen), **mi** (megfigyelés) és **miért baj** (alapelv és következmény).

##### Feladat: hat annotált lelet

1.  **Válassz egy szolgáltatást és egy feladatot** (például időpontfoglalás vagy jegyvásárlás), és járd végig a feladatot. Közben készíts képernyőképeket a kulcsmomentumokról (kezdés, döntés, hiba, visszaigazolás).
2.  **Hozz létre egy új FigJam- vagy Figma-fájlt,** és illeszd be a képernyőképeket egymás mellé, a feladat sorrendjében. Adj minden képernyőnek címet.
3.  **Jelöld meg a problémákat** a képen téglalappal vagy nyíllal. Egy jelölés egy problémát mutasson; a jelöléseket számozd.
4.  **Írd meg a leleteket** egy mellé tett cetlin vagy szövegdobozban, ebben a szerkezetben:
    - *Megfigyelés:* mit látsz (nem vélemény).
    - *Alapelv:* melyik heurisztika, WCAG elv vagy megtévesztő minta (3.4) érintett.
    - *Következmény:* mit okoz a felhasználónak (a persona szempontjából).
    - *Javítási irány:* mit változtatnál, és miért.
5.  **Végezz kézi akadálymentességi próbát:** a böngészőben a Tab billentyűvel járd végig a feladatot, és jegyezd fel, ha elvész a fókusz, vagy ha egy elem nem érhető el. Egy leletet ebből készíts.
6.  **Ellenőrizd a kontrasztot:** válassz egy szöveget és egy felületi elemet, mérd meg a kontrasztarányukat (kontrasztellenőrző eszközzel), és írd fel az eredményt. Ha a szám az AA szint alatt van, az lelet.
7.  **Készíts állapotlistát** egy külön szekcióban: normál, betöltő, üres, hiba, siker, tiltott. Mindegyikhez írd: megtaláltad-e, és ha igen, milyen minőségű.
8.  **Rendezd súlyosság szerint:** jelöld, melyik lelet a legnagyobb hatású (a súlyossági skála részletesebben a 8. fejezetben szerepel; most elég a „nagy / közepes / kicsi” besorolás indoklással).
9.  **Frissítsd a persona-t,** ha az audit új kockázatot mutatott, és jelöld, mi változott.
10. **Oszd meg a fájlt** az oktatóval.

##### Ellenőrzőlista

- Hat lelet van, mindegyik alapelvhez kötve és következménnyel.
- Legalább két lelet akadálymentességi.
- A leletek megfigyelések, nem „nem szép” típusú vélemények.
- A javítási irányok nem csak „szebb” megoldást javasolnak.
- Az állapotlista teljes.

##### Tanulási források

- [Nielsen Norman Group – 10 Usability Heuristics](https://www.nngroup.com/articles/ten-usability-heuristics/) (angol)
- [W3C – WCAG 2.2 gyorsreferencia](https://www.w3.org/WAI/WCAG22/quickref/) (angol)
- [Figma Learn – hivatalos súgó](https://help.figma.com/): képek beillesztése és megjegyzések

### Házi feladat – Használhatósági és akadálymentességi audit

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/03/03-00-homework/

Vizsgálj meg egy létező digitális szolgáltatást vagy versenytársat, amely a te projekted fő feladatához hasonló feladatot kínál. Az audit célja, hogy a tanult alapelvekkel (használhatósági heurisztikák, WCAG, állapotok) gyakorold a problémák felismerését és a javítás indoklását. Az audit eredménye a saját projektedhez is felhasználható: megmutatja, mire kell figyelned.

##### Leadandó

- megosztható FigJam- vagy Figma-link;
- a vizsgált szolgáltatás és a vizsgált feladat rövid leírása (kinek, milyen célra);
- legalább hat annotált lelet képernyőképekkel vagy képernyőrészletekkel; mindegyiknél: mi a probléma, melyik heurisztikát vagy WCAG elvet érinti, mi a következménye a persona számára, és milyen javítási iránnyal oldanád meg;
- legalább két lelet érintsen akadálymentességi kérdést (például kontraszt, billentyűzetes használat, szín mint egyetlen jelzés);
- ha a vizsgált feladatban megtévesztő mintát találsz (például rejtett költség, nehéz lemondás, félrevezető hozzájárulási ablak), jelöld külön, és javasolj tisztességes alternatívát;
- a vizsgált feladat állapotlistája (normál, betöltő, üres, hiba, siker, tiltott): melyik hiányzik vagy gyenge;
- a 2. házi feladat persona-jának frissítése, ha az audit alapján új kockázatot vagy igényt látsz (rövid jelöléssel, mi változott és miért);
- három használhatósági vagy akadálymentességi kockázat a **saját projekted** fő feladatára, mindegyikhez egy megelőző irány.

##### Értékelési szempontok

- A lelet megfigyelhető jelenséget ír le, nem véleményt („nem szép”, „nem intuitív”).
- A lelet kapcsolódik egy alapelvhez, és megmondja a felhasználói következményt.
- A javítási irány a felhasználói problémából következik, nem csak „tegyük szebbé”.
- A hozzáférhetőségi leletek nem csak automatikus eszköz eredményei; legalább egyet kézzel ellenőriztél (például csak billentyűzettel).

##### Tipp

Ne válassz túl nagy szolgáltatást. Egyetlen feladat (például időpontfoglalás, kosárba tétel, regisztráció) mélyebb auditot ad, mint a teljes oldal áttekintése.

---

## 4. fejezet — Projektindítás és problémafeltárás

### Projektindítás és problémafeltárás

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/04/04-00-overview/

A féléves projekt hatókörének rögzítése: mi a megoldandó feladat, kiket érint, és miből lesz látható a siker. A fejezet a projektbrief, az érintettek, a célfelhasználó és a user story kapcsolatát tárgyalja, majd a kutatás eredményét problémaállítássá, „How Might We” kérdésekké és priorizált megoldási irányokká alakítja. A gyakorlati lecke a FigJam-ben elkészíti a prioritási mátrixot.

- [Projektbrief és érintettek](https://pte-mik.github.io/info/ux-ui-hu/content/04/04-01-brief-and-stakeholders/)
- [Célfelhasználó, igény és user story](https://pte-mik.github.io/info/ux-ui-hu/content/04/04-02-target-user-needs-and-user-stories/)
- [Problémaállítás, ötletelés és priorizálás](https://pte-mik.github.io/info/ux-ui-hu/content/04/04-03-problem-statement-hmw-and-prioritization/)
- [Figma – FigJam: HMW-kérdések és prioritási mátrix](https://pte-mik.github.io/info/ux-ui-hu/content/04/04-04-figma-figjam-hmw-and-matrix/)

### Projektbrief és érintettek

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/04/04-01-brief-and-stakeholders/

##### Célok

A lecke végére a féléves projektet egyetlen, kezelhető feladatra tudod szűkíteni. Meg tudod különböztetni a brief bizonyított elemeit a feltételezésektől, és fel tudod térképezni, kiket érint egy döntés a végfelhasználón túl.

##### Miért kell brief?

A kutatás és az audit után sok ötlet, irány és lehetőség van előtted. Ilyenkor a legnagyobb veszély nem az, hogy kevés a lehetőség, hanem hogy mindent egyszerre szeretnél megoldani. A brief ezt védi ki: rögzíti, mit vállalsz és mit nem.

A kettős gyémántban (1. fejezet) itt vagyunk az első gyémánt csúcsánál: a feltárás után most szűkítünk. Egy jól megírt brief az a pont, ahová a projekt során visszatérhetsz, amikor egy új ötlet kiterjesztené a hatókört, vagy egy vita elvinné a figyelmet a fő feladatról. A valós projektekben gyakran a megrendelő írja az első változatát; a tervező feladata ilyenkor, hogy visszakérdezzen, és a kutatás alapján pontosítsa.

##### Mire való a brief?

> **Megjegyzés**
>
> Kulcsgondolat

> **Megjegyzés**
>
> A projektbrief nem marketingleírás és nem funkciólista. Azt rögzíti, milyen helyzetet vizsgálsz, miért fontos, kinek kell értéket teremtenie a megoldásnak, milyen keretek között dolgozol, és mit **nem** vállalsz.
>
> A **projektbrief** a projekt problémáját, célját, kereteit és nyitott kérdéseit rögzítő dokumentum. Nézzünk egy gyenge és egy jobb változatot:
>
> - **Gyenge:** „Tervezek egy appot az önkormányzati ügyintézéshez.” Ez túl sok emberre, folyamatra és következményre utal; nem lehet belőle tesztelhető feladatot kijelölni.
> - **Jobb:** „Megvizsgálom, hogyan tud egy lakos a lakossági parkolási engedély megújításához szükséges dokumentumokat azonosítani és online beadni anélkül, hogy több helyen ellentmondó információt keresne.” Itt már látszik a felhasználó, a feladat, a feltételezett akadály és a tervezhető határ.
>
> ## A brief alapvető elemei
>
> Egy féléves projekthez általában elegendő, ha a brief a következőket tartalmazza. A példa ugyanezt a helyzetet folytatja: egy önkormányzat lakossági parkolási engedélyének online megújítását.
>
> | Elem | Kérdés | Példa |
> |----|----|----|
> | Problémakör | Milyen helyzetet vizsgálsz? | A lakossági parkolási engedély éves megújítása |
> | Célfelhasználó | Kinek tervezel? | Első alkalommal online megújító lakos, akinek a régi engedélye hamarosan lejár |
> | Elsődleges feladat | Mit akar elérni? | Hiánytalan kérelmet beadni a szükséges dokumentumokkal |
> | Jelenlegi helyzet | Hogyan oldja meg ma? | Személyesen az ügyfélszolgálaton vagy e-mailben; sok kérelem hiányosan érkezik |
> | Szervezeti cél | Mit szeretne az önkormányzat? | Kevesebb hiánypótlásra visszaküldött kérelem |
> | Korlátok | Mi szab határt? | Az elektronikus azonosítás és a díjfizetési rendszer nem módosítható; az engedély csak a lakcímhez tartozó zónára szólhat |
> | Kutatási kérdések | Mit nem tudsz még? | Melyik dokumentumot nehéz a lakosoknak előkeresni? |
> | Sikerkritérium | Honnan tudod, hogy jobb? | A résztvevő öt percen belül hiánytalan kérelmet ad be, és tudja, mikortól érvényes az új engedély |
> | Kizárások | Mit nem vállalsz? | Parkolási bírságok, látogatói engedélyek, a díjfizetési rendszer |
>
> A **kizárás** különösen fontos. Kimondja, hogy a projekt nem foglalkozik például a háttérrendszer fejlesztésével, a fizetéssel vagy minden lehetséges felhasználói szereppel. A kizárás nem gyengeség, hanem tudatos döntés.
>
> Minden mondatnál kérdezd meg, honnan származik. A briefet indíthatja megbízói információ, saját megfigyelés vagy előzetes kutatás, de ezeket ne mosd össze. A „lakosok nem tudják, melyik dokumentum kell” lehet kutatandó feltételezés, míg az „ügyfélszolgálat nyilvántartja, hány kérelmet küld vissza hiánypótlásra” ellenőrizhető tény. Használd az 1. fejezetben tanult bizonyítékcímkéket.
>
> ## Hatókör és döntési fegyelem
>
> A **hatókör** (scope) a projektben vállalt és tudatosan kizárt feladatok határa. A hatókör szűkítése nem a probléma kicsinyítése, hanem a tanulás feltétele. Ha egy prototípusban mindent meg akarsz tervezni (keresést, fiókkezelést, értesítést, fizetést, adminfelületet), egyik döntést sem fogod érdemben kutatni vagy tesztelni. Válassz egy magas értékű, nagy bizonytalanságú feladatot, és rajzolj köré világos kezdetet és véget.
>
> Hasznos kérdés: melyik ponton lenne a felhasználó számára a legnagyobb veszteség, ha hibázna vagy feladná? Ez lehet a megfelelő szolgáltatás kiválasztása, az adatok ellenőrzése vagy a visszaigazolás értelmezése. A briefnek nem az a célja, hogy mindenre választ adjon, hanem hogy kijelölje, mely kérdések érdemelnek kutatást.
>
> A hatókör a projekt során hajlamos magától nőni: „ha már itt vagyunk, tegyük bele a…”. Ezt a jelenséget **hatókör-kúszásnak** (scope creep) nevezik. A brief kizárási listája az eszköz ellene: egy új ötletnél megnézheted, kizártad-e korábban, és ha be akarod venni, tudatosan döntesz arról, mi kerüljön ki helyette.
>
> Egy féléves projektben sokkal erősebb eredmény egyetlen, nagy kockázatú feladat jól kutatott és tesztelt megoldása, mint tíz csak megrajzolt képernyő.
>
> ## Kik az érintettek?
>
> Az **érintett** (stakeholder) olyan személy vagy szervezet, akire a szolgáltatás vagy egy tervezési döntés hatással van, vagy aki hatással van rá. A célfelhasználón kívül is vannak érintettek. Egy ügyintézési felületen érintett lehet az ügyintéző, aki hiányos kérelmeket kap; az önkormányzat vezetése, amely a szabályt adja; az IT-üzemeltetés, amely a rendszert fenntartja; és a lakos segítője, például egy hozzátartozó, akihez elakadáskor fordul.
>
> Az érintetti térkép nem azt jelenti, hogy mindenkinek külön terméket építesz. Azt jelenti, hogy látod, ki ad adatot, ki hoz szabályt, ki viseli a hiba következményét, és ki lehet később döntéshozó.
>
> A parkolási engedély megújításánál:
>
> | Érintett | Cél / érdek | Hatás a projektre | Nyitott kérdés |
> |----|----|----|----|
> | Lakos (célfelhasználó) | Időben, egyszeri beadással megkapni az engedélyt | A fő feladat | Melyik dokumentumot nem tudja kéznél tartani? |
> | Ügyfélszolgálati ügyintéző | Kevesebb hiányos kérelem és telefonos érdeklődés | Ő bírálja el a kérelmet | Mennyi időt vesz el ma a hiánypótlások kezelése? |
> | Önkormányzat vezetése | Szabályos, ellenőrizhető engedélyezés | Dönt a szabályokról | Elfogadható-e a dokumentum fényképe az eredeti helyett? |
> | IT-üzemeltetés | Karbantartható, biztonságos rendszer | Technikai korlát | Milyen elektronikus azonosítás érhető el? |
>
> Ez korán felfedi a konfliktusokat. A lakos gyorsan, akár egy dokumentum nélkül is be szeretné adni a kérelmet, a vezetés viszont csak hiánytalan kérelmet akar elbírálni. A jó terv nem feltétlenül választ egyikük helyett: ha a kérelem piszkozatként menthető, és beadás előtt látszik, mi hiányzik még, az mindkét oldal terhét csökkentheti.
>
> Hasznos kiegészítés a **hatás–érdekeltség rács**: két tengelyen helyezed el az érintetteket aszerint, mennyire érinti őket a projekt, és mennyire tudnak hatni rá.
>
> ```
> quadrantChart
>     title Érintettek a parkolási engedélynél
>     x-axis Kis érdekeltség --> Nagy érdekeltség
>     y-axis Kis hatás --> Nagy hatás
>     quadrant-1 Szorosan bevonni
>     quadrant-2 Elégedetten tartani
>     quadrant-3 Figyelni
>     quadrant-4 Tájékoztatni
>     Önkormányzat vezetése: [0.7, 0.85]
>     IT-üzemeltetés: [0.35, 0.7]
>     Ügyfélszolgálati ügyintéző: [0.8, 0.4]
>     Lakossági egyesület: [0.55, 0.2]
> ```
>
> A nagy hatású és nagy érdekeltségű szereplőkkel (itt az önkormányzat vezetése) érdemes korán egyeztetni, a kis hatásúakat elég tájékoztatni. Az ügyfélszolgálati ügyintéző kis döntési hatású, de nagyon érintett: az ő tapasztalata a kutatásban is értékes.
>
> ## Példa: a csoportszoba-foglalás briefje
>
> A kiinduló kérés a könyvtárvezetéstől: „Kellene egy online foglalási rendszer a csoportszobákhoz.” A rövid kutatás (néhány hallgatói interjú és egy délelőtt a pult mellett) azt mutatta, hogy a hallgatók nem a foglalás módja miatt panaszkodnak leginkább, hanem azért, mert nem látják előre, mikor van szabad szoba, ezért sokszor hiába mennek be. A könyvtárosok pedig azt mondták, hogy sok lefoglalt szoba üresen áll, mert a foglaló csoport nem jelenik meg.
>
> A brief ezért erre szűkít:
>
> > *Vizsga előtti időszakban csoportban tanuló hallgatók számára szabad csoportszoba megtalálása és lefoglalása a csoport közös időpontjára, a meg nem jelenő foglalások csökkentésével.*
>
> A brief kizárja az egyéni olvasóhelyeket és a beléptetőrendszert, de a korlátok között rögzíti, hogy a kulcsot továbbra is a pultnál kell felvenni. Az érintetti táblázat megmutatja, hogy a meg nem jelenő foglalók kezelése a vezetés döntése, ezért ez külön nyitott kérdés a briefben, amelyet a vezetéssel egyeztetni kell, mielőtt a csapat tervezne rá.
>
> ## Gyakori tévhitek
>
> | Állítás | Pontosítás |
> |----|----|
> | „A brief az ügyfél dolga, nem a tervezőé.” | A tervezőnek is meg kell értenie, és szükség esetén vissza kell kérdeznie a keretekre. |
> | „Minél több funkciót tartalmaz, annál jobb.” | A brief fókuszt ad; a kizárások ugyanolyan fontosak, mint a vállalások. |
> | „Az érintettek térképe felesleges egy hallgatói projektben.” | Már egy egyszerű táblázat is megmutatja a rejtett konfliktusokat és korlátokat. |
>
> ## Röviden
>
> - A brief rögzíti, mit vállalsz és mit nem, és megnevezi az állítások forrását.
> - A hatókör szűkítése a tanulás feltétele; a kizárási lista véd a hatókör-kúszás ellen.
> - Az érintetti táblázat és a hatás–érdekeltség rács feltárja, kinek mi a célja, ki ad adatot, ki dönt, és ki viseli a következményt.
>
> ## Ellenőrző kérdések
>
> 1.  Mi az az egyetlen feladat, amelyet a projektedben végig tudsz kutatni és tesztelni?
> 2.  Melyik briefállításod tény, és melyik csak feltételezés?
> 3.  Ki viselné a legnagyobb következményt, ha a fő feladat hibázna, és hol helyezkedik el a hatás–érdekeltség rácson?
> 4.  Mit zársz ki tudatosan a projektből, és miért?
>
> 
>
> Jegyzetek
>
> 
>
> **Egyszerűsítések és korlátok**
>
> - A parkolási engedély és a csoportszoba-foglalás példája kitalált.
> - A hatás–érdekeltség rács a projektmenedzsmentből átvett, egyszerűsített eszköz; a negyedek elnevezése forrásonként eltér.
>
> 
>
>

### Célfelhasználó, igény és user story

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/04/04-02-target-user-needs-and-user-stories/

##### Célok

A lecke végére a célfelhasználót a feladat szempontjából tudod leírni, a kimondott kérést meg tudod különböztetni a mögöttes szükséglettől, és olyan user story-t tudsz írni elfogadási feltételekkel, amely célt és értéket rögzít, nem képernyőt. Felismered, miért veszélyes egyetlen elképzelt „átlagfelhasználóra” optimalizálni.

##### Miért fontos ez a brief után?

A brief megnevezte a célfelhasználót, a 2. fejezetben pedig készítettél egy personát. Itt azt vizsgáljuk meg, hogyan használjuk ezeket a tervezési döntésekben. A persona a kutatás sűrítménye; a célfelhasználó-leírás a *projekt* döntési szűrője; az igény és a user story pedig az a nyelv, amellyel a felhasználó céljából feladatot teszünk. A három szorosan összefügg, de más a szerepük.

A user story azért is fontos, mert ez az a forma, amelyben a tervezői szándék eljut a fejlesztőcsapathoz. Sok csapat ebből a formából vezeti le a fejlesztési feladatokat. Ha a story jól rögzíti a célt és az elfogadás feltételét, a fejlesztő a tervező jelenléte nélkül is tudja, mit kell elérnie.

##### A célfelhasználó nem demográfiai címke

> **Megjegyzés**
>
> Kulcsgondolat

> **Megjegyzés**
>
> A „25–60 éves városi lakosok” túl széles meghatározás ahhoz, hogy tervezési döntést segítsen. Az életkor vagy a lakóhely önmagában ritkán mondja meg, mit kell egy felületen előrehozni, hogyan kell elnevezni egy műveletet, vagy mennyi segítségre van szükség. A célfelhasználót a helyzet, a cél, az előzetes tudás, a rendelkezésre álló idő, az eszköz és a hiba következménye alapján írd le.
>
> A **célfelhasználó** az a felhasználói helyzet vagy szereplő, akinek a feladatára a megoldást optimalizáljuk. „Parkolási engedélyét első alkalommal online megújító lakos, aki kevés ideje alatt szeretné megérteni, milyen dokumentumokra van szüksége, és fél attól, hogy lejár a régi engedélye” már használható leírás. Kijelölheti, hogy a rendszernek egyértelműen kell kommunikálnia a követelményeket, a határidőt és a beadás sikerét. Nem jelenti azt, hogy mindenki pontosan ilyen; azt jelenti, hogy erre a nagy jelentőségű helyzetre tervezzük az első változatot.
>
> ### Elsődleges és másodlagos szereplők
>
> Egy folyamatban több embernek lehet más feladata. Az **elsődleges szereplő** az, akinek a fő feladatára optimalizálunk. A **másodlagos szereplő** olyan érintett, aki a folyamatban más céllal vesz részt: például az ügyintéző, aki ellenőrzi az adatot, vagy a hozzátartozó, aki segít a kitöltésben. Konfliktus esetén mondd ki, kié az elsőbbség az adott képernyőn. A kéreleműrlap a lakos feladatát segíti; ettől még az ügyintéző igényét (teljes, értelmezhető adat) figyelembe kell venni.
>
> ### Különböző képességek és körülmények
>
> A célfelhasználó-leírásban gondolj az eltérő hozzáférési helyzetekre is. Van, aki telefonon, rossz hálózaton intézi a feladatot; van, aki képernyőolvasót vagy nagyítást használ; van, aki ismeri a szakzsargont, más pedig most találkozik vele először. Nem kell minden kombinációt personává alakítani, de a kritikus, kizáró feltételeket azonosítsd. Ha egy feladat csak egérrel és gyors hálózaton végezhető el, a szolgáltatás valós célközönsége szűkebb, mint gondolnánk.
>
> ## Kérés, cél és szükséglet
>
> A **felhasználói igény** az az érték, amelyet a felhasználó el szeretne érni, vagy az a kockázat, amelyet el szeretne kerülni. A kimondott kérés nem mindig azonos a mögöttes igénnyel. Klasszikus példa egy banki alkalmazás felhasználója, aki ezt kéri: „Legyen Excel-export a számlatörténetből!” Ha megkérdezzük, mire használná, kiderülhet, hogy évente egyszer a könyvelőjének kell leadnia az adott évi kiadásait. Az export csak egy lehetséges megoldás; lehet, hogy egy előre szűrt, éves kimutatás PDF-ben jobban szolgálná, vagy az, hogy a könyvelő közvetlenül, a hozzájárulásával kérhesse le.
>
> Három szintet érdemes megkülönböztetni:
>
> | Szint | Példa | Megjegyzés |
> |----|----|----|
> | **Kérés** | „Legyen Excel-export.” | Megoldásötlet |
> | **Cél** | „Le akarom adni az éves kiadásaimat a könyvelőnek.” | Kívánt eredmény |
> | **Szükséglet** | „Kevés munkával, hibátlanul teljesíteni az adóügyi kötelezettségemet.” | Mögöttes érték és kockázat |
>
> Kutatásban ezért kérdezd meg: milyen helyzetben hangzott el a kérés? Mit próbált akkor elérni? Milyen következményt akart elkerülni? Milyen kerülőutat használt? A szükségletet úgy fogalmazd meg, hogy ne tartalmazza a felület konkrét formáját. „A felhasználónak biztosan tudnia kell, hogy a kérelme hiánytalan” szükséglet; a „kell egy zöld pipa” megoldásötlet.
>
> ## User story: szándék, nem specifikáció
>
> A **user story** rövid megfogalmazás a felhasználó szerepéről, céljáról és várt értékéről. Általános alakja:
>
> > **\[Szerep\]ként szeretnék \[célt\], hogy \[érték vagy következmény\].**
>
> Például: „Engedélyét első alkalommal online megújító lakosként szeretném ellenőrizni, hogy minden szükséges dokumentumot feltöltöttem-e, hogy ne küldjék vissza a kérelmemet hiánypótlásra.” A user story nem sorolja fel a gombokat, oldalakat és adatbázismezőket. Azok későbbi megoldási döntések.
>
> Egy jó story nem túl tág. A „lakosként szeretném intézni az ügyeimet” nem segít prioritást választani. Egy féléves projekthez a storyból ki kell tudni jelölni egy kezdőpontot, egy sikeres végállapotot és azokat az információkat, amelyek a döntéshez szükségesek.
>
> ### Elfogadási feltételek
>
> A storyhoz a csapatok gyakran **elfogadási feltételeket** (acceptance criteria) írnak: ellenőrizhető állításokat arról, mikor tekinthető a story teljesítettnek. Ezek a sikerkritérium (1. fejezet) rokonai, de a fejlesztés szemszögéből fogalmazzák meg, mit kell a rendszernek tudnia. Egy elterjedt forma a **Given–When–Then** (adott helyzet – esemény – elvárt eredmény):
>
> > *Adott,* hogy a lakos két kötelező dokumentumból egyet töltött fel, *amikor* megnyitja a kérelem összefoglalóját, *akkor* látja, melyik dokumentum hiányzik, és onnan közvetlenül fel tudja tölteni.
>
> Az elfogadási feltétel is a viselkedést írja le, nem a képernyőt. Nem mondja meg, hogy piros felkiáltójel vagy lista legyen; azt mondja meg, mit kell a lakosnak látnia és megtehetnie.
>
> Hogyan kapcsolódik a story a többihez? A kutatás megmutatja az igényt és a személyt; a story rögzíti a célt és az értéket; a **sikerkritérium** (1. fejezet) és az elfogadási feltétel megmondja, honnan tudjuk, hogy teljesült; a **user flow** (5. fejezet) pedig lépésekre bontja. A tesztfeladatot (8. fejezet) már a storyból és a sikerkritériumból fogjuk levezetni.
>
> ## Példa: a mobilbank éves kimutatása
>
> Egy bank alkalmazásában a visszajelzések között gyakran szerepel az „Excel-export” kérése. A csapat öt rövid interjút készít olyan ügyfelekkel, akik ezt kérték. Kiderül, hogy közülük négyen egyéni vállalkozók vagy őstermelők, akik évente egyszer, az adóbevallás előtt adják le a kiadásaikat a könyvelőjüknek, és ma ezt úgy oldják meg, hogy tizenkét havi kivonatot töltenek le egyenként, majd kézzel gyűjtik ki a releváns tételeket.
>
> A célfelhasználó tehát nem „aki Excelt szeret”, hanem: „számláját vállalkozási kiadásokra is használó ügyfél, aki évente egyszer, határidő előtt, kevés idővel készíti elő az adatait a könyvelőnek, és attól tart, hogy kihagy egy tételt.”
>
> User story: „Számláját vállalkozási kiadásokra is használó ügyfélként szeretném egy lépésben lekérni egy év kiadásait, hogy a könyvelőm hiánytalan adatból dolgozhasson, és ne kelljen tizenkét kivonatot átnéznem.”
>
> Elfogadási feltétel: *Adott,* hogy az ügyfél kiválaszt egy naptári évet; *amikor* lekéri a kimutatást; *akkor* egyetlen fájlt kap az év összes terhelésével, dátum szerint rendezve, és a fájl a könyvelő által használt formátumban (például táblázatként) is letölthető.
>
> Figyeld meg, hogy az Excel-export a megoldás része maradhat, de már nem a kiindulópont. Ha a teszt azt mutatja, hogy a könyvelők inkább egy szabványos formátumot kérnek, a story ugyanaz marad, csak a megoldás változik.
>
> ## Gyakori tévhitek
>
> | Állítás | Pontosítás |
> |----|----|
> | „A persona minden részletét ki kell tölteni.” | Csak azt rögzítsd, ami tervezési döntést változtat. |
> | „Ha a felhasználó funkciót kér, azt kell megépíteni.” | A funkció az ő megoldási javaslata; a mögöttes cél és akadály vizsgálata a tervező feladata. |
> | „A user story a fejlesztési feladatlista rövid változata.” | A story a szándékot és az értéket rögzíti; a fejlesztési feladatok ebből vezethetők le később. |
> | „Az elfogadási feltétel a képernyő leírása.” | A rendszer elvárt viselkedését írja le, a megjelenési forma nélkül. |
>
> ## Röviden
>
> - A célfelhasználót helyzet, cél, tudás, idő, eszköz és kockázat jellemzi, nem a demográfia; az elsődleges szereplőre optimalizálunk, de a másodlagosakat is látni kell.
> - A kimondott kérés mögött cél és szükséglet van; a szükségletet felületi forma nélkül fogalmazd meg.
> - A user story szerepet, célt és értéket rögzít; az elfogadási feltétel (Given–When–Then) ellenőrizhetővé teszi a fejlesztés számára is.
>
> ## Ellenőrző kérdések
>
> 1.  Milyen helyzet teszi különösen fontossá a fő feladatot a projektedben?
> 2.  Melyik funkciókérés mögött lehet más, mélyebb szükséglet, és hogyan derítenéd ki?
> 3.  Írj egy elfogadási feltételt a saját user story-dhoz Given–When–Then formában.
> 4.  Miért nem tartalmazhat a user story képernyőelemeket?
>
> 
>
> Jegyzetek
>
> 
>
> **Források és továbbolvasás**
>
> - Mike Cohn: *User Stories Applied* (2004). A user story és az elfogadási feltétel klasszikus leírása, angolul.
>
> **Egyszerűsítések és korlátok**
>
> - A parkolási engedély és a banki példa kitalált. A Given–When–Then forma a viselkedésvezérelt fejlesztés (BDD) gyakorlatából terjedt el; a csapatok sokféle változatát használják.
>
> 
>
>

### Problémaállítás, ötletelés és priorizálás

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/04/04-03-problem-statement-hmw-and-prioritization/

##### Célok

A lecke végére a kutatási insightokból problémaállítást tudsz írni, abból „How Might We” kérdéseket tudsz képezni, megoldási irányokat tudsz ötletelni, és egy indokolt módszerrel (hatás–kivitelezhetőség mátrix) ki tudod választani, melyik irányt viszed tovább.

##### Miért kell a kutatás és a megoldás közé egy lépés?

A kutatás után két csapda leselkedik. Az egyik: az első jó ötletbe kapaszkodunk, és onnantól nem keresünk tovább. A másik: annyi insight és ötlet van, hogy nem tudunk választani. A problémaállítás, a HMW-kérdések és a priorizálás ezt a két kockázatot kezeli.

Segítenek előbb **bővíteni** a lehetőségeket (több megoldásirány), majd **szűkíteni** (indokolt választás). Ezt a váltakozó mozgást **diverge–converge** (bővítés–szűkítés) gondolkodásnak hívják, és ez rajzolja ki a kettős gyémánt alakját is (1. fejezet). A két mozgást érdemes időben is szétválasztani: aki ötletelés közben már értékel, az kevesebb és óvatosabb ötletet kap.

```
flowchart LR
    A["Kutatás<br>insightok"] --> B["Problémaállítás<br>(szűkítés)"]
    B --> C["HMW-kérdések<br>(bővítés)"]
    C --> D["Ötletelés<br>(bővítés)"]
    D --> E["Priorizálás<br>(szűkítés)"]
    E --> F["Kiválasztott irány"]
```

##### Problémaállítás

> **Megjegyzés**
>
> Kulcsgondolat

> **Megjegyzés**
>
> A problémaállítás nem megoldás, hanem a kutatásból következő, egymondatos összegzés arról, kinek mi a problémája, és miért számít. Ha jól sikerül, a csapat minden tagja ugyanazt érti rajta, és a megoldási ötletek mérhetők hozzá.
>
> A **problémaállítás** (problem statement) a felhasználó, a helyzet vagy akadály és a következmény tömör megfogalmazása. A házi feladat szerkezete:
>
> > **A \[felhasználótípus\] problémája az, hogy \[helyzet vagy akadály\], ami miatt \[negatív következmény\].**
>
> Az 1. fejezet problémakerete részletesebb volt (felhasználó, helyzet, cél, akadály, következmény). A problémaállítás ennek a kutatás utáni, **sűrített** változata. A különbség az, hogy most már bizonyítékból dolgozunk.
>
> Hogyan ellenőrizd?
>
> - **Kutatásból jön?** Van mögötte insight, és tudod, melyik.
> - **Nem tartalmaz megoldást?** Ha benne van, hogy „app”, „szűrő” vagy „chatbot”, át kell írni.
> - **Elég szűk?** Egyetlen feladatra vonatkozik.
> - **Elég tág?** Nem zárja ki a jó megoldásokat.
>
> ## How Might We (HMW)
>
> A **How Might We** (HMW, magyarul „hogyan lehetne…”) a problémaállításból képzett nyitott kérdés, amely megoldási irányt hív elő anélkül, hogy konkrét megoldást nevezne meg. A három szó mindegyikének szerepe van:
>
> - **How** (hogyan): feltételezi, hogy a megoldás létezik.
> - **Might** (lehetne): megengedi a kísérletezést, nem kötelez.
> - **We** (mi): közös, csapatmunka.
>
> A HMW mérete számít. A túl tág kérdés nem ad irányt („Hogyan lehetne jobbá tenni a tömegközlekedést?”), a túl szűk már egy megoldást rejt („Hogyan lehetne egy nagyobb »Vásárlás« gombot tenni a kezdőképernyőre?”).
>
> Technika: vedd a problémaállítás egy elemét (az akadályt, a következményt, a helyzetet), és fordítsd át kérdéssé. Hasznos irányok:
>
> - **az akadály megszüntetése:** „Hogyan lehetne a jegyvásárlást a tervezés előtt elvégezni?”
> - **a következmény enyhítése:** „Hogyan lehetne elkerülni, hogy egy elmaradt vásárlás miatt bírságot kapjon?”
> - **a helyzet megfordítása:** „Hogyan lehetne, hogy ne kelljen előre jegyet venni?”
>
> Egy problémaállításból 5–10 HMW-kérdés is készülhet; ezekből 3–5-öt választasz ki a továbbvitelhez.
>
> ## Ötletelés
>
> Az **ötletelés** (ideation) célja, hogy sok különböző megoldásirányt gyűjts, mielőtt választasz. Az első szabály: **a mennyiség előbb jön, mint a minőség.** A kritika később következik, mert a korai kritika leállítja a gondolkodást.
>
> Egy gyors, egyénileg is használható módszer a **Crazy 8s**: hajts félbe egy lapot háromszor, így nyolc mező lesz rajta, és nyolc perc alatt rajzolj nyolc különböző ötletet a kiválasztott HMW-re. Minden mezőre egy perc jut. A gyorsaság miatt a kezdeti, kézenfekvő ötleteken túl is eljutsz, mert a harmadik-negyedik perc után már ki kell lépned a megszokott megoldásokból.
>
> Fontos szabályok:
>
> - Ne értékelj ötletelés közben.
> - Építs mások ötleteire („igen, és…”).
> - Engedd a szokatlan ötleteket is; a kivitelezhetőséget később vizsgáljuk.
> - Egy ötlet egy cetlire kerüljön, rövid leírással (mit csinál, kinek, mikor).
>
> Digitálisan, FigJamben cetlikre írhatsz egy-egy ötletet, és színnel jelölheted, melyik HMW-hez tartozik.
>
> ## Priorizálás: hatás–kivitelezhetőség mátrix
>
> Ötletből sok lesz, kapacitásból kevés. A **priorizálás** az ötletek indokolt sorba rendezése. Az egyik legegyszerűbb eszköz a **2×2-es hatás–kivitelezhetőség mátrix** (impact–effort):
>
> - vízszintes tengely: **kivitelezhetőség**, vagyis mennyire könnyű megvalósítani a projekt keretei között;
> - függőleges tengely: **hatás**, vagyis mennyit old meg a felhasználó problémájából a kutatás alapján.
>
> A négy negyed:
>
> 1.  **Nagy hatás, könnyű:** először ezeket.
> 2.  **Nagy hatás, nehéz:** érdemes vizsgálni, esetleg szűkíteni.
> 3.  **Kis hatás, könnyű:** kisebb „bónuszok”, csak ha marad idő.
> 4.  **Kis hatás, nehéz:** általában elhagyjuk.
>
> A pozicionálás **vita, nem számítás**: a lényeg, hogy a hatást a kutatásra alapozd (melyik insightot oldja meg?), a kivitelezhetőséget pedig a projekt kereteire. Jelöld, mi a bizonyíték és mi a feltevés; a „könnyű megvalósítani” például gyakran feltevés, amelyet egy fejlesztővel érdemes ellenőrizni.
>
> Kiegészítő módszer a **pontszavazás** (dot voting): mindenki ugyanannyi pontot kap, és szétosztja az ötletek között. A szavazat nem dönt, de megmutatja, mi iránt nagy az érdeklődés, és hol van vita, amelyet érdemes kibeszélni.
>
> ## Példa: jegyvásárlás a megállóban
>
> Egy városi közlekedési társaság mobilalkalmazásáról szóló kutatásban a résztvevők rendszeresen az utolsó pillanatban, a megállóban próbáltak jegyet venni. Az insight: a jegyvásárlás az alkalmazásban öt lépés (bejelentkezés, jegytípus, zóna, fizetés, aktiválás), és a busz megérkezéséig erre gyakran nincs idő, ezért egyesek jegy nélkül szállnak fel.
>
> **Problémaállítás:** „Az alkalmanként utazó városlakó problémája az, hogy a jegyvásárlás az alkalmazásban több lépésből áll, és a megállóban, a busz érkezése előtti percekben nem végezhető el biztonságosan, ami miatt jegy nélkül utazik, és bírságot kockáztat.”
>
> **HMW-kérdések:**
>
> 1.  Hogyan lehetne a leggyakoribb jegyet egyetlen mozdulattal megvenni?
> 2.  Hogyan lehetne a vásárlást a megálló előtt, nyugodt pillanatban elvégezni?
> 3.  Hogyan lehetne, hogy a felszállás után is legyen idő a vásárlásra, szabályosan?
>
> **Ötletek** (részlet): „Ugyanaz, mint legutóbb” gomb a kezdőképernyőn; értesítés, amikor a felhasználó a szokásos megállója közelébe ér; előre megvett, később aktiválható jegyek; bankkártyás érintéses fizetés a járművön; jegyvásárlás az okosóráról; havi bérlet ajánlása a gyakori utazóknak.
>
> ```
> quadrantChart
>     title Hatás és kivitelezhetőség
>     x-axis Nehezen kivitelezhető --> Könnyen kivitelezhető
>     y-axis Kis hatás --> Nagy hatás
>     quadrant-1 Először ezt
>     quadrant-2 Tervezd meg, tesztelj
>     quadrant-3 Később vagy soha
>     quadrant-4 Gyors apróságok
>     Legutóbbi jegy gomb: [0.8, 0.8]
>     Előre vett jegyek: [0.6, 0.7]
>     Érintéses fizetés: [0.15, 0.85]
>     Okosóra: [0.3, 0.25]
>     Bérletajánló: [0.75, 0.3]
> ```
>
> A mátrixon a „Legutóbbi jegy” gomb nagy hatású (a résztvevők többsége mindig ugyanazt a jegyet veszi) és könnyen kivitelezhető. Az érintéses fizetés hatása még nagyobb lehet, de a járművek átalakítását igényli, ami messze túlmutat a projekt keretein; ez a „tervezd meg, tesztelj” negyedbe kerül, és a briefben külön ötletként rögzíthető a megrendelőnek. A csapat a „Legutóbbi jegy” gombot és az előre vett jegyeket viszi tovább.
>
> Az indoklás rögzíti: „A legutóbbi jegy gombja az időhiányra válaszol, ezt az interjúk öt résztvevőjéből négy említette. Az okosórás vásárlás feltételezésen alapul; egyik résztvevő sem használ okosórát utazáskor.”
>
> ## Gyakori tévhitek
>
> | Állítás | Pontosítás |
> |----|----|
> | „A HMW egy trükkös szóhasználat.” | A megfogalmazás célja, hogy ne zárjon ki irányt, és csapatként lehessen gondolkodni. |
> | „Ötletelésnél a legjobb ötletet kell megtalálni.” | A cél a sok és változatos ötlet; a választás külön lépés. |
> | „A mátrix objektív.” | A pozíciók becslések; az az érték, hogy kimondjuk a bizonyítékot és a feltevést. |
> | „Ha kiválasztottuk az irányt, kész vagyunk.” | A választott irány hipotézis; a prototípus és a teszt dönti el, működik-e. |
>
> ## Röviden
>
> - A problémaállítás a kutatásból következő, egymondatos összegzés: felhasználó, akadály, következmény, megoldás nélkül.
> - A HMW-kérdés nyitott, de irányt ad; az ötletelésnél a mennyiség és a kritika elhalasztása számít.
> - A hatás–kivitelezhetőség mátrix indokolt sorrendet ad, ha kimondjuk a bizonyítékot és a feltevést.
>
> ## Ellenőrző kérdések
>
> 1.  Melyik insightra épül a problémaállításod, és hogyan ellenőrzöd, hogy nincs benne megoldás?
> 2.  Miért túl szűk a „Hogyan lehetne nagyobb gombot tenni a kezdőképernyőre?” kérdés, és hogyan tágítanád?
> 3.  Miért kell az ötletelést és az értékelést időben szétválasztani?
> 4.  Milyen feltevést tartalmaz a mátrixod, amelyet ellenőrizni kellene, és kivel?
>
> 
>
> Jegyzetek
>
> 
>
> **Források és továbbolvasás**
>
> - [How Might We (IDEO Design Kit)](https://www.designkit.org/methods/how-might-we.html) – a módszer leírása, angolul.
> - A Crazy 8s a Google Ventures design sprint módszeréből ismert: Jake Knapp és mtsai: *Sprint* (2016), angolul.
>
> **Egyszerűsítések és korlátok**
>
> - A közlekedési példa kitalált; az ötletek elhelyezése a mátrixon a módszer bemutatására szolgál.
>
> 
>
>

### Figma – FigJam: HMW-kérdések és prioritási mátrix

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/04/04-04-figma-figjam-hmw-and-matrix/

##### Cél

Ezen az alkalmon FigJamben végigviszed a 4. házi feladat teljes gondolati útját: problémaállítás, HMW-kérdések, ötletelés, mátrix és indoklás. A FigJam itt műhely-eszközként (workshop) működik: gyors, vizuális, mások bevonásával is használható.

##### A FigJam mint műhelyeszköz

Egy tervezői műhely lépései sorrendben követik egymást, és minden lépésnek külön térre van szüksége. A FigJamben ezt szekciókkal oldjuk meg: minden fázis egy szekció, amit a résztvevők sorban töltenek. Hasznos eszközök:

- **Időzítő:** az ötleteléshez adott időt (például 8 perc) vizuálisan is látják.
- **Szavazás (dot voting):** mindenki kap néhány pontot, amit szabadon elhelyezhet az ötleteken.
- **Sablonok:** a FigJam sablonjai között találsz 2×2-es mátrix-, ötletelési és retrospektív sablont. Nem kötelező használni, de gyorsítják a munkát.
- **Megjegyzések és emoji-reakciók:** gyors, nem verbális visszajelzés.

Ha egyedül dolgozol, kérj meg egy-két hallgatótársat, hogy szavazzanak vagy ötleteljenek. Egyedül is megoldható, de más szemmel több irányt találsz.

##### Feladat: a 4. házi feladat boardja

1.  **Új oldal vagy új szekció:** nevezd el „4. Probléma és irányok”.
2.  **Tedd ki a brief lényegét** (egy szekcióban): probléma, célfelhasználó, fő feladat, sikerkritérium, kizárások. Mellé az érintetti táblázat: használhatsz a FigJam táblázat-eszközét.
3.  **Írd meg a user story-t** egy külön cetlin.
4.  **Fogalmazd meg a problémaállítást** a „A \[felhasználótípus\] problémája az, hogy… ami miatt…” szerkezetben. Kösd nyilakkal a 2. házi insightjaihoz, hogy látszódjon a bizonyíték.
5.  **Írj legalább három HMW-kérdést** külön színű cetlikre. Ellenőrizd mindegyiknél: nem túl tág, nem megoldás.
6.  **Ötletelj:** állítsd be az időzítőt 8 percre, és minden HMW-hez írj minél több ötletet cetlikre (egy ötlet, egy cetli). Legyen legalább nyolc ötlet összesen. Ne értékeld őket.
7.  **Szavazz:** adj magadnak (és ha van, a társaidnak) 3–5 pontot, és szavazz azokra, amelyek szerinted a legnagyobb problémát oldják meg.
8.  **Építsd fel a 2×2-es mátrixot:** rajzolj két tengelyt (hatás és kivitelezhetőség), és helyezd el rajta az ötleteket. A cetlire írd rá, mi a bizonyíték a hatásra (melyik insight), és melyik feltevésre épül a kivitelezhetőség.
9.  **Válassz irányt:** jelöld meg a kiválasztott ötletet vagy ötleteket, és írj 3–5 mondatos indoklást: miért ezt, mit hagysz el, mi marad bizonytalan.
10. **Jelöld a feltevéseket:** egy külön színnel, amit később ellenőrizni kell.
11. **Oszd meg a boardot** az oktatóval.

##### Ellenőrzőlista

- A problémaállítás a kutatásból következik, és nincs benne megoldás.
- Legalább három HMW van, mindegyik nyitott és irányt ad.
- Legalább nyolc ötlet van; több különböző irányt képviselnek.
- A mátrixon a pozíciók mellett van indoklás.
- Az indoklásból kiderül, mi a bizonyíték és mi a feltevés.

##### Tanulási források

- [Figma Learn – hivatalos súgó](https://help.figma.com/): keress rá a „FigJam templates”, „timer” és „voting” kifejezésekre

### Házi feladat – Problémadefiniálás és lehetőségkeresés

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/04/04-00-homework/

Fogalmazd meg a projekt központi problémáját a kutatás és a persona alapján, majd vizsgálj több lehetséges megoldási irányt. A cél nem az, hogy az első ötletet védd, hanem hogy indokoltan válassz fókuszt.

##### Leadandó

- megosztható FigJam-link;
- egyoldalas projektbrief (probléma, célfelhasználó, elsődleges feladat, szervezeti cél, korlátok, sikerkritérium, kizárások) és érintetti táblázat;
- user story a fő feladathoz;
- problémaállítás ebben a szerkezetben: „A \[felhasználótípus\] problémája az, hogy \[helyzet vagy akadály\], ami miatt \[negatív következmény\].”;
- legalább három „How Might We…?” kérdés;
- a kérdésekből kiinduló megoldásötletek (legalább nyolc, rövid leírással);
- 2×2-es prioritási mátrix hatás és kivitelezhetőség tengelyekkel;
- rövid indoklás arról, mely megoldási irányt viszed tovább, és miért.

A boardon külön jelöld a kutatási bizonyítékot és a még nem ellenőrzött feltevéseket.

##### Értékelési szempontok

- A brief egyetlen, kutatható és tesztelhető feladatra szűkít, és megnevezi a kizárásokat.
- A problémaállítás a kutatásból következik, nem megoldásötlet.
- A HMW-kérdések nem sugallnak megoldást, és nem túl tágak.
- A mátrix indoklása érthető, és látszik, mi a bizonyíték, mi a feltevés.

---

## 5. fejezet — Információarchitektúra és feladatfolyamok

### Információarchitektúra és feladatfolyamok

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/05/05-00-overview/

A tartalom és a navigáció szervezése abból indul ki, ahogyan a felhasználó gondolkodik és dönt. A fejezet a tartalom, a címkézés, a kártyarendezés és a sitemap, majd a navigáció és a keresés, végül a feladatfolyamok és a kivételes állapotok összefüggéseit tárgyalja. A gyakorlati lecke FigJamben megrajzolja a sitemapet és a fő user flow-t.

- [Tartalom, címkézés és sitemap](https://pte-mik.github.io/info/ux-ui-hu/content/05/05-01-content-labels-and-sitemap/)
- [Navigáció és keresés](https://pte-mik.github.io/info/ux-ui-hu/content/05/05-02-navigation-and-search/)
- [User flow és kivételes állapotok](https://pte-mik.github.io/info/ux-ui-hu/content/05/05-03-user-flows-and-edge-cases/)
- [Figma – FigJam: sitemap, kártyarendezés és user flow](https://pte-mik.github.io/info/ux-ui-hu/content/05/05-04-figma-figjam-sitemap-and-flow/)

### Tartalom, címkézés és sitemap

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/05/05-01-content-labels-and-sitemap/

##### Célok

A lecke végére érted, hogy az információarchitektúra nem menüpontok listája, hanem a tartalom, a címkék és a döntési útvonalak felhasználói feladatokhoz igazított rendszere. Meg tudod különböztetni a szervezeti elnevezést a felhasználó nyelvétől, egyszerű módszerekkel (kártyarendezés, fa-teszt) ellenőrizni tudod egy szerkezet érthetőségét, és sitemapet tudsz készíteni.

##### Miért kell az információt szervezni?

Képzelj el egy könyvtárat, ahol a könyvek az érkezésük sorrendjében állnak a polcokon. Minden megvan, mégsem találsz semmit. Egy digitális felületen is így van: az információ megléte nem elég, a megtalálhatóság számít. Az információarchitektúra azt dönti el, **mi hol van, mi mit hív, és mi mihez kapcsolódik.** Ez hat a navigációra, a keresésre, a feladatfolyamra és a későbbi wireframe elrendezésére.

A kettős gyémántban itt lépünk át a kidolgozás szakaszába (1. fejezet). A kiválasztott irányt most szerkezetté alakítjuk, még mielőtt képernyőt rajzolnánk. Ha a szerkezet rossz, a legszebb képernyő sem segít: a felhasználó ott keres, ahol nincs semmi.

##### Hogyan keresi a felhasználó az információt?

> **Megjegyzés**
>
> Kulcsgondolat

> **Megjegyzés**
>
> Az emberek nem a rendszer belső felépítését látják. Célból, helyzetből, saját szavaikból és korábbi tapasztalatukból indulnak ki. Egy áramszolgáltató honlapján a szervezet számára logikus lehet az „ügytípusok” szerinti szerkezet, az ügyfél viszont olyan kérdéssel érkezik, hogy „mit kell tennem, ha elköltözöm?” vagy „hol diktálhatom be a mérőállást?”. Ha a navigáció csak belső folyamatneveket használ, a felhasználó nem tudja, melyik ajtón kell belépnie.
>
> Az **információarchitektúra** (IA) a tartalom, a kategóriák, a címkék és a navigáció feladatorientált szervezése. Nem minden tartalom egyformán fontos. Az IA eldönti, mi legyen az első szinten, mit mutassunk csak szükség esetén, és mely részletek segítik a döntést. A túl lapos szerkezet sok egyforma választást ad (ez Hick törvénye szerint lassítja a döntést, 3. fejezet); a túl mély szerkezet elrejti a célhoz vezető utat. A megfelelő mélység attól függ, milyen gyakran, milyen bizonyossággal és milyen következménnyel keresik az információt.
>
> A mentális modell fogalmát (a felhasználó elképzelése a rendszer működéséről) a 3. fejezetben ismertük meg. Itt az a kérdés, hogyan derítjük ki, **milyen a felhasználó mentális modellje a mi tartalmunkról**.
>
> ## Tartalomleltár és priorizálás
>
> Az IA első lépése a **tartalomleltár**: sorold fel, milyen információk és funkciók kellenek a fő feladathoz, és ezek közül melyik elsődleges, melyik másodlagos. Az elrendezés nem értékítélet a tartalomról, hanem a jelenlegi feladatot szolgálja. Egy áramszolgáltató ügyfélszolgálati oldalán például:
>
> | Tartalom | Fontosság a fő feladathoz | Hol jelenik meg? |
> |----|----|----|
> | Mérőállás bejelentése és határideje | Elsődleges | Kezdőlap, a számlák mellett |
> | Ügyek listája és intézésük módja | Elsődleges | Önálló szekció |
> | Szükséges adatok és dokumentumok ügyenként | Elsődleges | Az ügy oldalán |
> | Az ügyfélszolgálati irodák nyitvatartása | Másodlagos | Kapcsolat oldal, az ügyek alján |
> | Az általános szerződési feltételek teljes szövege | Harmadlagos | Dokumentumtár, hivatkozással |
>
> ## Címkék mint ígéretek
>
> Egy címke azt ígéri, hogy a kattintás után milyen tartalom vagy művelet következik. A „Továbbiak” és az „Információk” önmagában kevés ígéretet tesz. A „Mérőállás bejelentése”, „Számláim” vagy „Költözés bejelentése” konkrétabb. A jó címke:
>
> - **rövid,**
> - **a célközönség nyelvén szól,**
> - **a környezetében nem keverhető össze más fogalommal,**
> - **megmondja, mi van mögötte.**
>
> A címke ígéretét a navigációkutatásban **információs szagnak** (information scent) is nevezik: a felhasználó a címkék alapján „szimatolja”, merre van a keresett tartalom. Ha a szag gyenge vagy félrevezető, a felhasználó rossz ágon indul el, vagy feladja.
>
> ## Kártyarendezés
>
> A **kártyarendezés** (card sorting) olyan kutatási módszer, amelyben a felhasználók tartalmi elemeket csoportosítanak. Megtudod belőle, hogyan csoportosítanának a felhasználók, és milyen szavakat használnak a csoportokra.
>
> Lépések:
>
> 1.  Írd fel a tartalmi elemeket kártyákra (15–30 elem).
> 2.  A résztvevő csoportosítja őket úgy, ahogy neki logikus.
> 3.  Megkéred, hogy nevezze el a csoportokat.
> 4.  Több résztvevőtől gyűjtesz, és ismétlődő mintákat keresel.
>
> Két változat:
>
> - **Nyílt kártyarendezés:** a résztvevő maga alkotja meg a csoportokat és a neveiket. Új szerkezet kialakításához jó.
> - **Zárt kártyarendezés:** előre megadott kategóriák közé sorol. Meglévő szerkezet ellenőrzésére jó.
>
> Ez kis mintán is feltárhat váratlan elnevezéseket vagy kategóriákat. Nem végleges igazságot keresünk, hanem jelzést arra, hol tér el a tervező logikája a használóétól.
>
> ## Fa-teszt
>
> A kártyarendezés azt mutatja meg, hogyan *építenék* fel a felhasználók a szerkezetet. A **fa-teszt** (tree test) a fordított irányt vizsgálja: megtalálják-e a dolgokat egy *kész* szerkezetben. A résztvevő feladatot kap („Hol keresnéd, mit kell tenned, ha elköltözöl?”), és egy csak szövegből álló menüfában kell kattintania, grafikai elemek, keresőmező és dizájn nélkül. Így tisztán a szerkezetet és a címkéket teszteled.
>
> A fa-teszt két dolgot mér: sikerült-e a jó ágat megtalálni, és mennyit kellett közben visszalépni. Ha a résztvevők többsége először rossz ágon indul el, de végül megtalálja a helyét, az is fontos jelzés: a címke gyenge ígéretet tesz.
>
> ## Sitemap
>
> A **sitemap** a termék oldalainak vagy képernyőinek hierarchikus térképe: megmutatja, mi mi alatt van, és mi hogyan kapcsolódik. Nem a felhasználó útját mutatja (az a user flow, 5.3), hanem a *szerkezetet*.
>
> ```
> flowchart TD
>     A["Kezdőlap"] --> B["Ügyintézés"]
>     A --> C["Számláim"]
>     A --> D["Ügyek A–Z"]
>     A --> E["Kapcsolat"]
>     B --> B1["Költözés"]
>     B --> B2["Mérőállás"]
>     B --> B3["Szerződéskötés"]
>     B1 --> F["Szükséges adatok<br>és bejelentés"]
>     D --> B1
> ```
>
> Figyeld meg, hogy a „Költözés” oldal két helyről is elérhető: az „Ügyintézés” ágból és az „A–Z” mutatóból. Ez szándékos. Egy tartalomnak egy helye van a hierarchiában, de több úton is el lehet jutni hozzá.
>
> Tippek a sitemaphez:
>
> - A **fő feladathoz** vezető út legyen rövid: a kezdőlapról a lehető legkevesebb lépésben elérhető.
> - Jelöld, mely oldal belépési pont (kezdőlap, keresés), és melyek csak kapcsolatból érhetők el.
> - Ne rajzold meg minden ablakot és állapotot: a sitemap oldalszinten gondolkodik.
> - Egy ágban ne legyen túl sok közvetlen gyermek; ha kilencnél több, érdemes csoportosítani.
>
> ## Példa: a hallgatói ügyintézés átszervezése
>
> Egy egyetem hallgatói ügyintézési oldala a tanulmányi osztály belső felosztását követi: „Tanulmányi eljárások”, „Kreditelismerési eljárás”, „Méltányossági ügyek”, „Igazolások”. Az oldal minden információt tartalmaz, a hallgatók mégis telefonálnak.
>
> A csapat nyílt kártyarendezést végez nyolc hallgatóval, 24 kártyával (például „vizsgahalasztás”, „korábbi tárgy beszámítása”, „hallgatói jogviszony-igazolás”). Két mintázat rajzolódik ki. A hallgatók *élethelyzet* szerint csoportosítanak („Ha elmaradok a tanulmányaimmal”, „Ha papír kell valahová”), és a „kreditelismerés” szót egyikük sem használja, helyette „beszámítás” vagy „tárgy elfogadtatása” szerepel.
>
> Az új szerkezet első szintje feladatokra épül („Kérvények”, „Határidők”, „Igazolás kérése”), a kérvények elnevezései a hallgatók szavait használják, a hivatalos név pedig alcímként marad meg („Korábbi tárgy beszámítása (kreditelismerés)”), mert az űrlapokon és a szabályzatban azzal találkoznak. Az új szerkezetet egy fa-teszttel ellenőrzik: a „Hol kérnéd egy másik egyetemen teljesített tárgy elfogadását?” feladatot nyolc résztvevőből hét elsőre jó ágon oldja meg, míg a régi szerkezetben csak három.
>
> ## Gyakori tévhitek
>
> | Állítás | Pontosítás |
> |----|----|
> | „A pontos hivatalos név mindig a legjobb címke.” | Ha a célközönség nem ismeri, közérthető megnevezés kell, a hivatalos név kiegészítésként maradhat. |
> | „A több kategória részletesebb, tehát jobb.” | A választási költség nőhet, ha a különbségek nem érthetők. |
> | „A kártyarendezés megmondja a végleges szerkezetet.” | Jelzést ad a felhasználók logikájáról; a szerkezetet a tervező alakítja ki, és fa-teszttel ellenőrzi. |
> | „A sitemap a felhasználó útja.” | A sitemap a szerkezet; az útvonalat a user flow mutatja. |
>
> ## Röviden
>
> - Az IA a tartalom, a címkék és az útvonalak feladatorientált szervezése; a tartalomleltár megmutatja, mi elsődleges a fő feladathoz.
> - A címke ígéret; a kártyarendezés feltárja a felhasználók csoportosítását és szavait, a fa-teszt pedig azt, hogy megtalálják-e a dolgokat egy kész szerkezetben.
> - A sitemap a termék szerkezetét mutatja, nem az útvonalat; egy tartalomnak egy helye van, de több út vezethet hozzá.
>
> ## Ellenőrző kérdések
>
> 1.  Melyik címkét érthetné félre a projekted új használója, és mit ígér valójában?
> 2.  Mi a különbség a kártyarendezés és a fa-teszt között, és mikor melyiket választanád?
> 3.  Milyen belső szervezeti kategória nem egyezik a felhasználó kérdésével a te projektedben?
> 4.  Miért lehet egy oldalnak egy helye a hierarchiában, mégis több úton elérhető?
>
> 
>
> Jegyzetek
>
> 
>
> **Források és továbbolvasás**
>
> - [Card Sorting: Uncover Users' Mental Models (Nielsen Norman Group)](https://www.nngroup.com/articles/card-sorting-definition/) – angolul.
> - [Tree Testing (Nielsen Norman Group)](https://www.nngroup.com/articles/tree-testing/) – angolul.
> - Louis Rosenfeld, Peter Morville, Jorge Arango: *Information Architecture: For the Web and Beyond* (4. kiadás, 2015). Az információarchitektúra alapkönyve, angolul.
>
> **Egyszerűsítések és korlátok**
>
> - Az áramszolgáltatói és az egyetemi példa, valamint a fa-teszt eredményei kitaláltak.
>
> 
>
>

### Navigáció és keresés

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/05/05-02-navigation-and-search/

##### Célok

A lecke végére meg tudod fogalmazni, milyen kérdésekre kell a navigációnak válaszolnia, ismered a gyakori navigációs mintákat, el tudod dönteni, mikor jelent valódi értéket a keresés, és a találati, szűrési és nulla találatos állapotokat a felhasználói feladathoz tudod igazítani.

##### Miért különül el a navigáció és a keresés?

A sitemap megmutatja, mi hol van. A navigáció és a keresés azt oldja meg, **hogyan jut el oda a felhasználó**. A kettő nem egymás alternatívája, hanem kiegészíti egymást: a navigáció a böngészéshez és a rendszer megtanulásához kell, a keresés a már ismert dolog gyors eléréséhez.

A felhasználók eltérően viselkednek. Van, aki rögtön a keresőmezőhöz nyúl, és van, aki inkább böngészik, és a menüből tájékozódik. Ugyanaz az ember is váltogat: ha tudja, mit keres („Samsung Galaxy töltő”), keres; ha csak ötletet gyűjt („ajándék apának”), böngészik. A jó termék mindkettőt támogatja, a feladathoz igazított arányban.

##### Orientáció a rendszerben

> **Megjegyzés**
>
> Kulcsgondolat

> **Megjegyzés**
>
> A jó navigáció folyamatosan segít megválaszolni három kérdést: hol vagyok, mi található itt, és merre mehetek tovább? Ezekre nemcsak a kenyérmorzsa vagy a menü adhat választ. A lap címe, a kiválasztott menüpont kiemelése, a tartalom szerkezete és a visszalépés lehetősége együtt teremt tájékozódást.
>
> Az **orientáció** a felhasználó tudása a saját helyéről és a lehetséges következő lépéseiről. A navigációnak három szintjét szokás megkülönböztetni:
>
> - **Elsődleges navigáció:** a rendszer legfontosabb belépési pontjait mutatja, a gyakori, nagy értékű területeket.
> - **Másodlagos navigáció:** ritkább, de szükséges részeknek ad helyet.
> - **Helyi navigáció:** egy szakaszon belül segít, például lapozó, szűrő vagy fülek.
>
> Ne egyetlen óriási menüben próbálj minden tartalmat egyformán láthatóvá tenni. A navigáció célja nem az, hogy a teljes rendszer szerkezetét bemutassa, hanem hogy a következő értelmes döntést támogassa.
>
> ## Gyakori navigációs minták
>
> | Minta | Mikor jó? | Mire figyelj? |
> |----|----|----|
> | **Felső menüsor** | Asztali nézetben, kevés (3–7) főpont | Mobilon nem fér ki |
> | **Alsó fülsáv** (tab bar) | Mobilon, 3–5 egyenrangú, gyakran használt terület | Ne legyen több ötnél; mindig látszódjon, melyik aktív |
> | **Hamburgermenü** | Sok, ritkábban használt pont | A pontok rejtve vannak, ezért kevésbé találják meg őket |
> | **Oldalsó menü** | Admin- és többszintű felületek, asztali nézet | Szélességet foglal |
> | **Megamenü** | Sok kategóriájú webáruház vagy hírportál, asztali nézet | Csoportosítás és jól olvasható címkék nélkül átláthatatlan |
> | **Kenyérmorzsa** (breadcrumb) | Mély hierarchiában a hely mutatására | Nem helyettesíti a fő navigációt |
> | **Fülek** (tabs) | Egy oldalon belüli nézetek váltása | Egyszerre csak egy nézet látszik |
>
> A választás nem divatkérdés. Egy hírportálon, ahol az olvasók rovatok között (belföld, külföld, gazdaság, sport) mozognak, a felső menüsor a rovatokkal és a kiemelt aktív rovat a legjobb tájékozódást adja; mobilon a rovatok vízszintesen görgethető sávba kerülhetnek, mert a hamburgermenüben az olvasók ritkábban fedeznék fel őket. Egy mobilbankban viszont, ahol három-négy feladat (számlák, utalás, kártyák, profil) adja a használat nagy részét, az alsó fülsáv a hüvelykujj közelébe teszi őket.
>
> ## Mikor kell keresés?
>
> A keresés különösen hasznos, ha sok az egyedi tartalom (egy webáruház ezernyi terméke), a felhasználó ismert nevet vagy kifejezést keres, vagy ha több, egyformán fontos út létezik. Nem gyógyítja azonban a rossz címkézést. Ha a felhasználó nem tudja, mi a keresett dolog neve, a keresőmező önmagában kevés; ilyenkor kategóriák, példák, ajánlások vagy kérdésalapú belépési pontok segíthetnek.
>
> Tervezd meg, mi történik:
>
> - **gépeléskor:** javaslatok, a korábbi keresések megjelenítése;
> - **elgépelésnél:** elgépelés-tűrés, „Erre gondoltál: …?”;
> - **túl sok találatnál:** szűrés és rendezés;
> - **nulla találatnál:** lásd lent.
>
> ## Találati lista és szűrők
>
> A **szűrő** a találatok egy vagy több tulajdonság szerinti szűkítésére szolgáló vezérlő. A szűrés akkor jó, ha a felhasználó által valóban használt döntési szempontokra épül. Egy ruházati webáruházban a méret, az ár, a szín és a márka releváns; a raktárkód vagy a beszállító neve nem.
>
> A webáruházakban elterjedt a **fazettás szűrés** (faceted search): a szűrők a találatok tulajdonságaiból épülnek fel, és mindegyik lehetőség mellett látszik, hány termék felel meg neki („M (24)”, „L (18)”). Ez előre megmutatja, melyik választás vezet üres eredményhez, és melyik szűkít sokat.
>
> A találatnak annyi információt kell mutatnia, hogy a felhasználó meg tudja ítélni, érdemes-e megnyitnia. A cím önmagában ritkán elég: egy terméknél az ár, a fotó, az értékelés és az elérhetőség, egy hírnél a megjelenés ideje és a rovat számít. Jelöld a keresés vagy szűrés aktív feltételeit, és legyen egyszerű visszavonni őket. Ha a rendszer személyre szabott vagy valamilyen szempont szerint rendezett eredményt ad, azt is kommunikálja („Népszerűség szerint” vagy „Kiemelt ajánlat”); a rejtett rendezési logika bizalomvesztést okozhat.
>
> A **nulla találatos állapot** olyan keresési eredmény, amikor a feltételekhez nincs megjeleníthető tartalom. Az üres állapot általános tervezéséről a 3. fejezetben tanultál; a keresésben a nulla találat különösen gyakori. A jó állapot megőrzi a keresőszót, javasol hasonló keresést, felajánlja a szűrők törlését, és megmutatja, hova lehet fordulni.
>
> ## Példa: egy könyvesbolt keresője
>
> Egy online könyvesbolt kezdőlapján nagy keresőmező áll, a kategóriák egy hamburgermenüben rejtőznek. A keresési napló szerint a keresések jelentős része nem talál semmit, és a leggyakoribb sikertelen keresések között elgépelt szerzőnevek („Agata Cristie”, „Tolkein”) és témák („könyv 10 éves lánynak”) szerepelnek.
>
> A problémák két csoportba tartoznak. Az elgépelés a kereső hibája: kisebb elírásokkal is meg kell találnia a szerzőt. A témakeresés viszont azt jelzi, hogy az olvasók egy része nem tud konkrét címet, hanem böngészni szeretne, a böngészés lehetősége viszont el van rejtve.
>
> A javított változatban:
>
> - a kereső elírással is megtalálja a szerzőt, és jelzi: „Találatok erre: Agatha Christie”;
> - a kezdőlapon látható belépési pontok vannak a böngészéshez („Gyerekkönyvek korosztály szerint”, „Ajándékötletek”, „Újdonságok”);
> - a gyerekkönyveknél a korosztály fazettás szűrő, a lehetőségek mellett a találatok számával;
> - nulla találatnál a rendszer megtartja a keresőszót, felajánl rokon kategóriákat, és megmutatja az ügyfélszolgálat elérhetőségét („Nem találod? Írd meg, mit keresel, és segítünk.”).
>
> A sikert a keresési napló mutatja meg: csökken-e a nulla találatos keresések aránya, és a böngésző belépési pontokról indulók eljutnak-e egy termékoldalig.
>
> ## Gyakori tévhitek
>
> | Állítás | Pontosítás |
> |----|----|
> | „Ha van kereső, nincs szükség jó navigációra.” | A kereső ismert célra jó; a felfedezéshez és a fogalmak megtanulásához a szerkezet is kell. |
> | „Minél több szűrő, annál pontosabb a találat.” | A túl sok vagy rosszul érthető szűrő növeli a terhet, és elrejtheti a jó eredményt. |
> | „A hamburgermenü mobilon mindig jó választás.” | Elrejti a navigációt; ha a fő területek kevesek, a látható fülsáv jobb. |
>
> ## Röviden
>
> - A navigáció három kérdésre válaszol: hol vagyok, mi van itt, merre tovább; a minta a platformhoz és a használati gyakorisághoz igazodik, nem a divathoz.
> - A keresés kiegészítés, nem a rossz címkézés megoldása; tervezd meg a gépelést, az elgépelést, a sok és a nulla találatot is.
> - A szűrő a felhasználó döntési szempontjaira épüljön; a találat mutassa meg a döntéshez szükséges adatot.
>
> ## Ellenőrző kérdések
>
> 1.  Hol vagyok, mi van itt, merre tovább: hogyan válaszol ezekre a projekted navigációja?
> 2.  Melyik feladatban keresne a felhasználó ismert nevet, és melyikben böngészne inkább?
> 3.  Miért segít a fazettás szűrőben a lehetőségek melletti találatszám?
> 4.  Milyen következő lépést kínálna a projekted nulla találatos állapota?
>
> 
>
> Jegyzetek
>
> 
>
> **Források és továbbolvasás**
>
> - [Search Is Not Enough: Synergy Between Navigation and Search (Nielsen Norman Group)](https://www.nngroup.com/articles/search-not-enough/) – angolul.
> - A webáruházak keresésének és szűrésének részletes vizsgálata: [Baymard Institute – E-Commerce Search Usability](https://baymard.com/research/ecommerce-search), angolul.
>
> **Egyszerűsítések és korlátok**
>
> - A könyvesbolt példája kitalált.
>
> 
>
>

### User flow és kivételes állapotok

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/05/05-03-user-flows-and-edge-cases/

##### Célok

A lecke végére egy felhasználói célt lépésekre, döntési pontokra és rendszerállapotokra tudsz bontani. Érted, hogy a flow nem képernyők sorrendje, és hogy a kivételes állapotok megtervezése nélkül a fő út sem tekinthető késznek.

##### Miért kell a sitemap mellé flow?

A sitemap megmutatja, **mi van**. A user flow megmutatja, **hogyan halad át rajta a felhasználó egy konkrét cél felé**. Ugyanazon a sitemapen sok flow létezik (foglalás, módosítás, lemondás), és mindegyiknek más döntési pontjai és kivételei vannak.

A flow-ra azért van szükség, mert még képernyőrajzolás előtt megmutatja, hol hiányzik információ vagy lépés. Egy flow-diagramot percek alatt át lehet rendezni; egy elkészült képernyősort sokkal nehezebb. Ráadásul a flow az a dokumentum, amelyből a fejlesztő is látja, milyen ágakat kell kezelnie: ha egy ág nincs a flow-ban, jó eséllyel a kódban sem lesz rá terv.

##### Mit ábrázol a user flow?

> **Megjegyzés**
>
> Kulcsgondolat

> **Megjegyzés**
>
> A user flow a felhasználó útját mutatja a kiinduló helyzettől a cél eléréséig. Jelöli a felhasználó műveletét, a rendszer válaszát, a döntési pontot, a szükséges adatot, valamint a sikeres vagy sikertelen kimenetet. Nem kell minden apró UI-elemet beleírni; a döntéshez és a következményhez fontos lépések a lényegesek.
>
> A **user flow** a feladat elvégzéséhez vezető lépések, döntések és állapotok ábrázolása. A **fő út** (happy path) a leggyakoribb vagy elsődleges sikeres feladatút. Kezdd a felhasználói céllal, ne a nyitóképernyővel; például: „időpontot foglalni az orvoshoz”. Ezután írd le, milyen információt kell megtalálnia, milyen feltételt kell kiválasztania, mit ellenőriz a rendszer, és miből tudja a felhasználó, hogy sikerült. Ha több út is vezet a célhoz, azonosítsd, melyik a fő út, és miért.
>
> ### A flow jelölései
>
> A legtöbb diagram egyszerű jelekből áll (a FigJamben is ezek érhetők el):
>
> | Forma                 | Jelentés                         |
> |-----------------------|----------------------------------|
> | Lekerekített téglalap | Kezdet vagy vég                  |
> | Téglalap              | Lépés vagy képernyő              |
> | Rombusz               | Döntési pont (kérdés, igen/nem)  |
> | Nyíl                  | Haladási irány, rajta a feltétel |
>
> Három rokon fogalom, amelyeket ne keverj össze: a **user journey** (2. fejezet) a *tapasztalatot* írja le érzésekkel; a **user flow** a *lépéseket és a döntéseket*; a **wireflow** pedig olyan flow, amelyben a lépéseket kis wireframe-ek ábrázolják (6. fejezet).
>
> ## Döntési pontok és információigény
>
> A **döntési pont** olyan lépés, ahol a felhasználó vagy a rendszer több út közül választ. Minden döntési pontnál kérdezd meg: milyen információ kell a jó választáshoz, honnan érkezik, és mi történik, ha nincs meg? A „válassz időpontot” lépés nem elég részletes, ha nem jelzi, ki rendel az adott időpontban, mennyi ideig tart a vizsgálat, és milyen feltétellel lehet lemondani. A flow segít meglátni, ha egy későbbi képernyőre került olyan adat, amelyre korábban szükség lenne.
>
> Különösen figyelj a visszalépésre és a módosításra. A felhasználó nem mindig lineárisan halad: összehasonlít, meggondolja magát, adatot keres, vagy félbehagyja a folyamatot. A jó flow nem bünteti ezt, hanem megőrzi, amit ésszerű megőrizni, és világosan jelzi, mi változik.
>
> ## Kivételes állapotok
>
> A **kivételes állapot** (edge case) a normál feladatút folytatását megváltoztató hiba, hiány vagy alternatív helyzet. A kivételes állapot nem ugyanaz, mint a ritka eset. Ha elfogy egy időpont, megszakad a kapcsolat vagy hibás az adat, a fő feladat valódi helyzete változik meg. A flow-ban jelöld legalább a nagy hatású ágakat:
>
> - nincs találat vagy szabad időpont;
> - a felhasználó nem jogosult (például nem a rendelő körzetébe tartozik);
> - érvénytelen adat;
> - az erőforrás közben elfogyott (valaki más lefoglalta az időpontot);
> - megszakított művelet (kilépés, kapcsolat megszakadása);
> - sikeres lezárás.
>
> Nem minden kivételhez kell teljesen külön képernyősor. Némelyik mezőszintű visszajelzés, másik alternatív út vagy segítségkérési lehetőség. A fontos az, hogy a felhasználó értse, mi történt, mi maradt meg, és mit tehet most; ezek a 3. fejezet állapotaira épülnek.
>
> A programozásból ismerős lehet ez a gondolkodás: egy függvényt sem tekintünk késznek, ha csak a helyes bemenetre működik. A kivételes ágak megtervezése a felület „hibakezelése”.
>
> ## Hogyan készíts flow-t?
>
> 1.  **Jelöld ki a célt és a kezdőpontot.** Mi a felhasználó célja, honnan indul?
> 2.  **Írd le a fő utat** lépésről lépésre.
> 3.  **Keresd meg a döntési pontokat.** Hol kell választani, ellenőrizni vagy adatot megadni?
> 4.  **Adj minden döntési ponthoz információt:** mit tud a felhasználó, és mit kell tudnia.
> 5.  **Add hozzá a kivételes ágakat** a kockázat szerint.
> 6.  **Ellenőrizd a végét:** a felhasználó tudja-e, hogy sikerült vagy nem?
>
> ## Példa: online időpontfoglalás egy szakrendelésre
>
> Egy egészségügyi szolgáltató online időpontfoglalóját tervezzük. A fő út: szakrendelés kiválasztása → időpont kiválasztása → személyes adatok és a beutaló megadása → foglalás elküldése → visszaigazolás. A kutatás azonban több kritikus ágat mutatott: egyes szakrendelésekre csak beutalóval lehet foglalni; a választott időpontot a kitöltés közben más is lefoglalhatja; és a betegek jelentős része nem tudja, mit kell vinnie a vizsgálatra.
>
> ```
> flowchart TD
>     A(["Cél: időpont a szakrendelésre"]) --> B["Szakrendelés kiválasztása"]
>     B --> C{"Kell beutaló?"}
>     C -->|Igen, nincs| D["Tájékoztatás: hogyan szerezhető beutaló"]
>     C -->|Nem kell, vagy van| E["Szabad időpont kiválasztása"]
>     E --> F["Adatok megadása"]
>     F --> G{"Szabad még az időpont?"}
>     G -->|Nem| H["Közeli időpontok ajánlása,<br>az adatok megmaradnak"]
>     H --> F
>     G -->|Igen| I{"Érvényes adatok?"}
>     I -->|Nem| J["Hiba a mezőnél"]
>     J --> F
>     I -->|Igen| K(["Visszaigazolás: időpont, hely,<br>mit hozzon, lemondás módja"])
> ```
>
> Az ábrán három kivételes ág látható. A beutaló hiánya nem zsákutca: a felhasználó megtudja, mi a következő lépése. A közben elfogyott időpontnál a rendszer megtartja a már beírt adatokat, és közeli alternatívát kínál. A hibás adatnál a mezőnél kap visszajelzést. A visszaigazolás pedig nem egy egyszerű „Sikeres foglalás”: tartalmazza azt is, amire a betegnek a vizsgálat napján szüksége lesz.
>
> Ha a flow-ból kimaradna a „Szabad még az időpont?” döntési pont, a fejlesztőnek magának kellene kitalálnia, mi történjen ilyenkor, és könnyen olyan megoldás születne, amely a beteg összes adatát eldobja egy hibaüzenettel.
>
> ## Gyakori tévhitek
>
> | Állítás | Pontosítás |
> |----|----|
> | „A flow a képernyők sorrendje.” | A flow célhoz tartozó lépések, döntések és állapotok sora; egy lépéshez nem mindig tartozik külön képernyő. |
> | „A kivételes eset ritka, ráér később.” | A kivétel a fő feladat valódi helyzetét változtatja meg; sokszor ott vész el a felhasználó bizalma. |
> | „Minden kivételhez új képernyő kell.” | Lehet mezőszintű visszajelzés, alternatív út vagy segítség is. |
>
> ## Röviden
>
> - A user flow a célhoz vezető lépések, döntések és állapotok ábrája, a felhasználó céljától indulva.
> - A döntési pontnál mindig kérdezd meg: milyen információ kell, honnan jön, mi van, ha hiányzik?
> - A kivételes állapotok a fő feladat részei; a nagy hatású ágakat jelöld, és mindegyiknek legyen kimenete.
>
> ## Ellenőrző kérdések
>
> 1.  Mi a fő feladatod kezdő- és sikerállapota?
> 2.  Melyik döntési ponthoz hiányzik még fontos információ, és honnan szerezné meg a felhasználó?
> 3.  Mi történik a flow-dban, ha a felhasználó az utolsó lépés előtt meggondolja magát?
> 4.  Miért fontos, hogy egy kivételes ágnak is legyen kimenete?
>
> 
>
> Jegyzetek
>
> 
>
> **Egyszerűsítések és korlátok**
>
> - Az időpontfoglalási példa kitalált, és nem tükrözi egyetlen valós egészségügyi rendszer szabályait sem; a beutalási szabályok szolgáltatónként és szakrendelésenként eltérnek.
>
> 
>
>

### Figma – FigJam: sitemap, kártyarendezés és user flow

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/05/05-04-figma-figjam-sitemap-and-flow/

##### Cél

Ezen az alkalmon FigJamben megrajzolod az 5. házi feladat három fő elemét: a kártyarendezéssel ellenőrzött címkéket, a sitemapet és a fő feladat user flow-ját döntési pontokkal és kivételes állapotokkal. A gyakorlat végére a következő fejezetben wireframe-ekké alakítható szerkezeted lesz.

##### Diagramok a FigJamben

A FigJam alakzat- és összekötő-eszközei elegendők a sitemaphez és a flow-hoz. A legfontosabb szempont az **olvashatóság**: a diagram hasznos, ha valaki más első ránézésre megérti.

- **Alakzatok:** egy-egy alakzatban egy oldal (sitemap) vagy egy lépés (flow). Használd a standard jelöléseket: téglalap = lépés, rombusz = döntés, kerekített = kezdet/vég.
- **Összekötők:** a FigJam összekötői követik az alakzatot, ha mozgatod. A nyílra írhatsz feltételt („Igen”, „Hely betelt”).
- **Szekciók és színek:** a sitemapet és a flow-t külön szekcióba tedd. Egységes színkód segít: például zöld = sikeres vég, piros = hiba, szürke = külső rendszer.
- **Igazítás és eloszlás:** a FigJam segít egyenletesen elrendezni az elemeket; rendezett diagram megbízhatóbbnak látszik.

##### Feladat: az 5. házi feladat boardja

###### 1. Tartalomleltár és kártyarendezés

1.  Írd fel cetlikre a termék fő tartalmi elemeit és funkcióit (15–25 darab), egy elem egy cetli.
2.  Kérj meg legalább három embert, hogy csoportosítsák ezeket (nyílt rendezés), és nevezzék el a csoportokat. Ezt megtehetik a boardon is, vagy papíron és te rögzíted.
3.  Készíts összesítő szekciót: milyen csoportok ismétlődtek, milyen neveket használtak, mi lepett meg.

###### 2. Sitemap

4.  Rajzold meg a termék oldalainak hierarchiáját: egy kezdőlap, alatta a fő területek, alattuk a részoldalak.
5.  Jelöld a belépési pontokat, és emeld ki a fő feladathoz vezető legrövidebb utat.
6.  A címkék a kártyarendezés eredményére épüljenek; ahol eltértél, írd mellé, miért.

###### 3. User flow

7.  Rajzold meg a fő feladat flow-ját a felhasználói céltól a sikeres végig. Használd a rombuszt a döntési pontokhoz.
8.  Minden döntési pontnál írd mellé a szükséges információt (egy kis cetlivel).
9.  Adj hozzá legalább három kivételes ágat (például hiba, elfogyott hely, megszakítás), mindegyiknek legyen kimenete.
10. Jelöld színnel a sikeres és a hibás véget.

###### 4. Záró lépések

11. Jelöld meg, mely képernyők lesznek a 6. házi feladat wireframe-jei (a fő feladat 3–5 képernyője).
12. Oszd meg a boardot az oktatóval.

##### Ellenőrzőlista

- A kártyarendezésnek legalább három résztvevője volt.
- A sitemap a fő feladat útját rövidre fogja.
- A flow kezdete cél, nem képernyő.
- Minden döntési ponthoz tartozik információ, minden kivételes ághoz kimenet.
- A diagram külön olvasatlanul is érthető.

##### Tanulási források

- [Figma Learn – hivatalos súgó](https://help.figma.com/): keress rá a „FigJam flowchart”, „connectors” és „sections” kifejezésekre

### Házi feladat – Információs architektúra és user flow

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/05/05-00-homework/

Tervezd meg, milyen képernyőkből és funkciókból áll a kiválasztott megoldás, és hogyan jut el a felhasználó a fő feladatához. A struktúra a persona fő feladatát támogassa; ne a teljes elképzelt terméket próbáld lefedni.

##### Leadandó

- megosztható FigJam-link;
- tartalomleltár: milyen információk és funkciók szükségesek a fő feladathoz, fontossági sorrendben;
- a címkék ellenőrzése legalább három emberrel (rövid kártyarendezés vagy címkeérthetőségi próba) és a tanulságok;
- sitemap, amely megmutatja a képernyők hierarchiáját és kapcsolatát;
- a főbb képernyők és az általuk támogatott funkciók listája;
- a fő feladat user flow-ja döntési pontokkal, a fő úttal és legalább három kivételes állapottal;
- rövid jelölés arról, mely képernyők lesznek a 6. házi feladat wireframe-jei.

##### Értékelési szempontok

- A sitemapből és a flow-ból kiderül, hogyan jut el a felhasználó a fő feladatához.
- A címkék a felhasználók nyelvén szólnak, és legalább egy próbán átmentek.
- A flow kezdete a felhasználó célja, nem a nyitóképernyő.
- A kivételes állapotok a valódi kockázatokra épülnek.
- Ha egy funkció nem releváns a fő feladathoz, nem szerepel csak a példák kedvéért.

---

## 6. fejezet — Wireframe és vizuális hierarchia

### Wireframe és vizuális hierarchia

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/06/06-00-overview/

Gyors, olcsó képernyővázlatokkal tesszük vitathatóvá a szerkezetet, mielőtt a látvány részletei elterelnék a figyelmet. A fejezet bemutatja, hogyan lesz a user flow-ból wireframe, hogyan irányítja a figyelmet a hierarchia, az elrendezés és a szöveg, hogyan lesz a színekből, a betűkből és a rácsból következetes vizuális rendszer, és hogyan viselkednek a komponensek és a reszponzív nézetek. A gyakorlati lecke a Figma felületét és az Auto Layoutot tanítja a wireframe építéséhez.

- [Low-fi gondolkodás és képernyővázlat](https://pte-mik.github.io/info/ux-ui-hu/content/06/06-01-low-fi-and-screen-sketches/)
- [Hierarchia, elrendezés és szöveg](https://pte-mik.github.io/info/ux-ui-hu/content/06/06-02-hierarchy-layout-and-copy/)
- [Szín, tipográfia és rács](https://pte-mik.github.io/info/ux-ui-hu/content/06/06-03-color-typography-and-grid/)
- [Komponensek és reszponzív állapotok](https://pte-mik.github.io/info/ux-ui-hu/content/06/06-04-components-and-responsive-states/)
- [Figma – Felület, frame-ek, wireframe és Auto Layout](https://pte-mik.github.io/info/ux-ui-hu/content/06/06-05-figma-interface-wireframe-auto-layout/)

### Low-fi gondolkodás és képernyővázlat

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/06/06-01-low-fi-and-screen-sketches/

##### Célok

A lecke végére érted, miért a szerkezeti kérdések vizsgálatára való a low-fi wireframe. A user flow-ból képernyővázlatot tudsz készíteni, a képernyőn jelölni tudod a fő feladatot, az információt és az állapotot, és meg tudod különböztetni a szerkezeti döntést a későbbi vizuális kidolgozástól.

##### Miért nem a látvánnyal kezdünk?

Aki először tervez, hajlamos azonnal szép képernyőket rajzolni. Ez érthető: azt látjuk, és az tetszik a legjobban. A hátránya, hogy a visszajelzés is a látványra irányul. Ha a résztvevő azt mondja, hogy „szép ez a kék”, az semmit nem árul el arról, érti-e a felületet. A kidolgozott látványterv ráadásul késznek tűnik, és a csapat is nehezebben dob ki valamit, amibe órákat fektetett.

A wireframe ezt a félrevezetést kerüli el: szándékosan egyszerű, hogy a beszélgetés a szerkezetről és a működésről szóljon. Egy papírvázlatot öt perc alatt el lehet dobni, és újat rajzolni; ez a gyorsaság a lényege.

##### Miért kezdünk alacsony részletességgel?

> **Megjegyzés**
>
> Kulcsgondolat

> **Megjegyzés**
>
> A wireframe nem félkész látványterv. Gyors, alacsony részletességű modell, amelyen olcsón lehet vitatni a tartalmat, a sorrendet, az interakciót és a feladatfolyamot. Ha már az első változatban színekkel, képekkel, betűtípusokkal és kidolgozott illusztrációval dolgozunk, a visszajelzés könnyen ízlésre terelődik, miközben a fontos kérdés az lenne, hogy a résztvevő egyáltalán észreveszi-e a parkolási időkorlátot.
>
> A **low-fidelity (low-fi)** terv alacsony részletességű, gyorsan módosítható modell. A **wireframe** a felület szerkezetét és hierarchiáját mutató, alacsony részletességű képernyővázlat. Low-fi lehet papír, tábla, egyszerű Figma-fájl vagy bármely eszköz, amely gyorsan módosítható. A részletességet a kérdéshez igazítsd: ha azt vizsgálod, mi legyen a képernyők sorrendje, elég néhány doboz és címke; ha azt, hogy az emberek megértik-e egy hibaüzenet nyelvét, a valósághű szöveg már fontosabb.
>
> A részletesség skálája:
>
> | Szint | Mit mutat? | Mikor jó? |
> |----|----|----|
> | Kézi vázlat | Dobozok, vonalak, címkék | Ötletelés, gyors elrendezési vita |
> | Low-fi wireframe | Szürke blokkok, valódi címkék, hierarchia | Szerkezet, feladatsor tesztelése |
> | Mid-fi | Pontos elrendezés, valós tartalom, kevés stílus | Tartalom és bizalom vizsgálata |
> | High-fi | Végleges színek, képek, stílusok | Vizuális hatás, bemutató, átadás |
>
> Ebben a leckében low-fi szinten dolgozunk; a vizuális rendszerrel a 6.3 lecke foglalkozik.
>
> ## A flow-ból képernyő
>
> Ne üres vászonnal kezdj. Vedd elő a user flow-t, és minden fontos állapothoz kérdezd meg:
>
> - Mit kell a felhasználónak itt tudnia?
> - Mit kell eldöntenie?
> - Mit tehet, milyen műveletek közül választhat?
> - Miből látja a következményt?
>
> Egy időpontválasztó képernyőnek például nemcsak naptárt kell mutatnia. A döntéshez fontos lehet a helyszín, az időtartam, az ár, a szabad helyek száma és a korábbi választás megváltoztatásának módja is.
>
> Rajzold ki a normál út mellett az üres, a betöltő vagy a hibaállapotot is. Nem kell minden állapotot teljesen kidolgozni, de a flow kritikus pontjain jelezd, mi történne. A vázlat célja, hogy a csapat és a tesztelő ugyanarról a rendszerviselkedésről beszéljen.
>
> ### Egy képernyő felépítése
>
> Egy wireframe-en általában a következő rétegek látszanak:
>
> 1.  **Cím, kontextus:** hol vagyok?
> 2.  **Fő információ:** ami a döntéshez kell.
> 3.  **Elsődleges művelet:** a képernyő fő feladatát támogató legfontosabb művelet.
> 4.  **Másodlagos lehetőségek:** kisebb hangsúlyú alternatívák.
> 5.  **Állapot:** betöltés, hiba, siker jelzése, ha releváns.
>
> ## Mit jelölj egy wireframe-en?
>
> Az **elsődleges művelet** a képernyő fő feladatát támogató, legfontosabb felhasználói művelet. Egy képernyőn általában egy van. Ha kettő vagy három „versenyez”, az gyakran annak a jele, hogy a képernyő több feladatot próbál egyszerre megoldani.
>
> Az **annotáció** a vázlathoz kapcsolt rövid magyarázat egy viselkedésről vagy feltételezésről. Komplex elemnél írd le benne a feltételezést: például „csak a szabad időpontok választhatók”, „a hibaüzenet a mező elhagyásakor jelenik meg”, vagy „visszalépéskor a korábbi adat megmarad”. Ez megakadályozza, hogy a képernyő kinézetéből mindenki mást olvasson ki. Az annotációk később az átadásnál (9. fejezet) a fejlesztőnek is fontos információt hordoznak.
>
> ## Mit ne tegyél a wireframe-be?
>
> - Ne használj véglegesnek látszó színeket, fotókat és illusztrációkat.
> - Ne válassz betűtípust díszítésből; egy semleges, jól olvasható betű elég.
> - Ne használj „Lorem ipsum” helykitöltő szöveget ott, ahol a szöveg a feladat része (címke, gomb, hibaüzenet). Ott valódi szöveget írj, mert a szöveg maga is tervezési döntés.
> - Ne rajzold meg az összes képernyőt egyszerre; a fő feladat kritikus állapotait készítsd el és próbáld ki először.
>
> ## Példa: egy parkolóalkalmazás első vázlatai
>
> Egy városi parkolóalkalmazás fő feladata: a sofőr az autója mellett állva elindítja a parkolást, és nem kap bírságot. Az első papírvázlat a kezdőképernyőre nagy térképet tesz a parkolási zónákkal, alá egy keresőmezőt, a „Parkolás indítása” gomb pedig a menü második szintjére kerül.
>
> A csapat három kollégával kipróbálja a vázlatot: „Most álltál meg a Main Streeten. Indítsd el a parkolást.” Mindhárman a térképen keresik a saját helyüket, és egyikük sem biztos benne, melyik zónában áll. A tanulság nem vizuális, hanem szerkezeti: a sofőr a döntés pillanatában nem térképet akar nézni, hanem azt szeretné tudni, hol áll most, és mennyibe kerül.
>
> A második vázlat sorrendje ezért:
>
> 1.  cím és kontextus: „Itt állsz: Main Street, 2-es zóna” (a helymeghatározás alapján, módosítható);
> 2.  fő információ: óradíj és a maximális parkolási idő;
> 3.  elsődleges művelet: „Parkolás indítása” nagy gombja, a rendszám előre kitöltve;
> 4.  másodlagos: „Másik zóna választása”, a térkép mint opcionális nézet;
> 5.  állapot: ha a helymeghatározás nem pontos, a zóna mellett figyelmeztetés jelenik meg.
>
> Annotáció a zóna mellett: „Ha a helymeghatározás pontatlansága nagyobb 50 méternél, a rendszer nem választ zónát automatikusan, hanem kéri a megerősítést.” A változtatás nem ízlésből, hanem a döntési sorrendből következik, és a második próbán már mindhárom résztvevő egy percen belül elindította a parkolást.
>
> ## Gyakori tévhitek
>
> | Állítás | Pontosítás |
> |----|----|
> | „A wireframe-nek csúnyának kell lennie.” | Nem a csúnyaság a cél, hanem hogy a részletek ne takarják el a szerkezeti kérdést. |
> | „Előbb minden képernyőt meg kell rajzolni.” | Először a fő feladat kritikus állapotait készítsd el és próbáld ki. |
> | „A low-fi nem tesztelhető.” | Sok navigációs, tartalmi és hierarchiai kérdéshez éppen a low-fi a legjobb eszköz. |
> | „A wireframe a végső képernyő színek nélkül.” | A wireframe szerkezeti modell; a végső megjelenés más döntéseket is hoz. |
>
> ## Röviden
>
> - A wireframe szándékosan egyszerű, hogy a szerkezetről és a működésről szóljon a visszajelzés; a részletességet a vizsgált kérdéshez igazítsd.
> - A user flow minden fontos állapotához tartozzon képernyővázlat, a kritikus kivételekkel együtt; egy képernyőnek általában egy elsődleges művelete van.
> - Az annotáció rögzíti a viselkedést és a feltételezést, hogy mindenki ugyanazt olvassa ki a vázlatból.
>
> ## Ellenőrző kérdések
>
> 1.  Melyik user flow-állapotodhoz hiányzik még a képernyővázlat?
> 2.  Mi az elsődleges művelet minden vázlatodon, és van-e olyan képernyő, ahol több is versenyez?
> 3.  Milyen feltételezést kell annotációban rögzítened?
> 4.  Miért ne használj helykitöltő szöveget a gombokon és a hibaüzenetekben?
>
> 
>
> Jegyzetek
>
> 
>
> **Egyszerűsítések és korlátok**
>
> - A parkolóalkalmazás példája kitalált.
>
> 
>
>

### Hierarchia, elrendezés és szöveg

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/06/06-02-hierarchy-layout-and-copy/

##### Célok

A lecke végére a felhasználó feladata alapján vizuális és tartalmi hierarchiát tudsz kialakítani. Érted, hogy a méret, a pozíció, az üres tér, a kontraszt, a csoportosítás és a mikroszöveg együtt irányítja a figyelmet, és hogy nem a „minél nagyobb gomb” a hierarchia egyetlen eszköze.

##### Miért fontos a figyelem tervezése?

Egy képernyőn a felhasználó nem olvas, hanem pásztáz. Másodpercek alatt dönti el, hova néz, mit ért meg, és merre lép tovább. Ha a tervező nem irányítja a tekintetet, az véletlenszerűen vándorol, és a felhasználó a legharsányabb elemre kattint, nem a legfontosabbra.

A hierarchia az az eszköz, amellyel a tervező előre eldönti, mi legyen az első, a második és a harmadik dolog, amit a felhasználó észrevesz. Ez nem esztétikai, hanem tartalmi döntés: a wireframe-en eldöntöttük, mi a fő információ és a fő művelet, most ezt tesszük láthatóvá.

##### A figyelem tervezése

> **Megjegyzés**
>
> Kulcsgondolat

> **Megjegyzés**
>
> A képernyőn minden elem versenyez a figyelemért. Ha minden cím nagy, minden gomb erős színű, minden információ kiemelt, akkor valójában semmi sem kap egyértelmű prioritást. A hierarchia azt közli, mit érdemes először észrevenni, mit kell megérteni a döntéshez, és mi lehet másodlagos vagy csak szükség esetén elérhető.
>
> A **vizuális hierarchia** a figyelem és az információs prioritás elrendezése vizuális eszközökkel. Eszközei:
>
> | Eszköz | Hogyan hat? |
> |----|----|
> | **Méret** | A nagyobb elem előbb vonzza a tekintetet |
> | **Súly és szín** | A vastagabb, sötétebb vagy telítettebb színű elem hangsúlyos |
> | **Kontraszt** | A környezetétől eltérő elem kiugrik (a kontrasztról lásd a 3. fejezetet) |
> | **Pozíció** | A lap tetején és (balról jobbra író nyelveken) a bal oldalon lévő elemek előbb látszanak |
> | **Üres tér** | Az elemet körülvevő hely kiemeli és elválasztja |
> | **Közelség** | Ami közel van egymáshoz, összetartozónak látszik |
> | **Ismétlés** | Az azonos stílus azonos szerepet jelez |
>
> Egyszerű próba a hierarchia ellenőrzésére a **hunyorítás**: nézz rá a képernyőre résnyire húzott szemmel, vagy erősen elmosva. Ami még ekkor is kiugrik, az a hierarchia teteje. Ha ez nem a fő információ vagy a fő művelet, a hierarchia rossz.
>
> ## Elrendezés és csoportosítás
>
> ### Gestalt-elvek röviden
>
> A pszichológia **Gestalt-elvei** azt írják le, hogyan érzékelünk egyes elemeket csoportként. Három különösen hasznos a felületek tervezésében:
>
> - **Közelség:** az egymáshoz közel lévő elemeket összetartozónak látjuk. Egy mező címkéje legyen közelebb a saját mezőjéhez, mint az előzőhöz; egy árhoz kapcsolódó feltétel ne egy távoli lábjegyzetben jelenjen meg.
> - **Hasonlóság:** a hasonlóan formázott elemeket azonos szerepűnek olvassuk. Ezért kell a linkeknek és a gomboknak következetes kinézet.
> - **Közös terület (keret):** a közös keret vagy háttér csoportot jelöl. De ne bontsd túl sok dobozra a képernyőt; a túl sok keret zajt kelt, és sokszor elég a közelség is.
>
> A csoportok között hagyj elég teret, hogy a szerkezet látható legyen. A térközöket érdemes **rendszerbe** szervezni: egy alapegység (például 8 képpont) többszörösei (8, 16, 24, 32) következetes ritmust adnak, és a döntéseket is egyszerűsítik. Erről a következő leckében részletesebben lesz szó.
>
> ### Olvasási minták
>
> A felhasználók a tartalmat többnyire **pásztázva** olvassák: előbb a fontos címet, majd a kiemelt kulcsszavakat, majd az ismerős elemeket. A Nielsen Norman Group szemkövetéses vizsgálatai alapján ismert **F-minta** azt írja le, hogy a szöveges oldalakat gyakran két vízszintes sávban, majd a bal oldal mentén lefelé haladva pásztázzuk. Ez nem törvény, hanem figyelmeztetés: ha a címek és a bekezdések első szavai nem hordoznak információt, az olvasó átsiklik rajtuk, a jobb alsó sarokba tett kulcsinformációt pedig könnyen elnézi.
>
> ### Reszponzív elrendezés
>
> Az elrendezésnek a képernyőméret változásakor is meg kell őriznie a logikáját. Mobilon nem csak összenyomjuk az asztali nézetet: eldöntjük, milyen sorrendben kapja a felhasználó az információt, mi marad látható és mi nyitható meg szükség esetén. A részleteket a 6.4 lecke tárgyalja.
>
> ## Mikroszöveg
>
> A **mikroszöveg** (microcopy) rövid, feladatot támogató felületi szöveg: gombok, címkék, súgók, hibaüzenetek, üres állapotok szövege. Ezek a rövid feliratok a feladat részei, és gyakran ezek döntik el, hogy a felhasználó biztos-e a lépésében. A felület szövegeiért felelős szakember az **UX-író** (UX writer); kisebb csapatokban ez a tervező feladata.
>
> Szabályok:
>
> - **A gomb a következményt nevezze meg.** A „Tovább” csak akkor jó, ha a kontextus egyértelmű. A „Rendelés leadása” vagy „Fizetés: 49,90 €” önmagában is megmondja, mi fog történni.
> - **Használd a felhasználó nyelvét,** ne a rendszerét. A címke ne a belső állapotot tükrözze („Tranzakció feldolgozva”), hanem azt, ami a felhasználó számára történt („A pénzt elküldtük”).
> - **A magyarázat a döntés helyén legyen,** ne egy külön súgóoldalon. Kritikus műveletnél a szöveg csökkentheti a kockázatot: a „Véglegesítés” mellett jelenjen meg, mi válik véglegessé.
> - **A hangnem legyen következetes** és tisztelettudó, különösen hibánál.
>
> | Gyenge | Jobb | Miért? |
> |----|----|----|
> | „Küldés” | „Rendelés leadása” | A gomb megnevezi a következményt |
> | „Hiba történt.” | „Nem sikerült menteni. A módosításaid megmaradtak, próbáld újra.” | Megmondja, mi történt, és mi a teendő |
> | „Nincs adat.” | „Még nincs kedvenc terméked. A szív ikonnal mentheted el őket.” | A helyzetet és a következő lépést adja meg |
>
> ## Példa: egy webáruház pénztároldala
>
> Egy webáruház pénztároldalán a „Tovább” gomb mellett ugyanakkora, ugyanolyan színű „Vissza a vásárláshoz” gomb áll, fölöttük egy élénk színű sáv hirdeti a „Kiegészítők 20% kedvezménnyel” ajánlatot, a szállítási díj pedig kis betűvel, az oldal alján jelenik meg. A teszten a résztvevők nem biztosak benne, melyik gomb fejezi be a rendelést, és többen meglepődnek a végösszegen.
>
> A hunyorításos próba megmutatja a hibát: a legerősebb elem a kedvezménysáv, nem a rendelés összegzése és nem a fő művelet. A javítás nem több szín, hanem a hierarchia rendbetétele:
>
> - a fő művelet egyértelmű feliratot kap („Fizetés: 49,90 €”), és egyedüli hangsúlyos gomb a képernyőn;
> - a visszalépés kevésbé hangsúlyos, de elérhető, szöveges linkként;
> - a végösszeg a szállítási díjjal együtt a gomb fölé kerül, a tételek közelébe (közelség);
> - a kiegészítő ajánlat másodlagos helyre, a kosár oldalára kerül, mert a pénztárban elvonja a figyelmet a fő feladatról (és ha félrevezetően tálalnák, megtévesztő mintává válna, 3.4).
>
> ## Gyakori tévhitek
>
> | Állítás | Pontosítás |
> |----|----|
> | „A hierarchia kizárólag vizuális stílus.” | A tartalom sorrendje és megfogalmazása ugyanúgy hierarchiát teremt. |
> | „A rövid szöveg mindig jobb.” | A túl rövid, homályos felirat növeli a bizonytalanságot. |
> | „Minél nagyobb, annál jobb.” | A nagy elem csak akkor hasznos, ha tartalmilag fontos; ha minden nagy, semmi sem hangsúlyos. |
> | „Az üres tér pazarlás.” | Az üres tér csoportosít, kiemel, és pihenőt ad a szemnek. |
>
> ## Röviden
>
> - A hierarchia eszközei a méret, a súly, a kontraszt, a pozíció, az üres tér, a közelség és az ismétlés; tartalmi okkal használd őket, és hunyorítással ellenőrizd.
> - A közelség és a hasonlóság összetartozóvá tesz; a felhasználók pásztáznak, ezért a címek és az első szavak hordozzanak információt.
> - A mikroszöveg a feladat része: a gomb nevezze meg a következményt, a magyarázat pedig a döntés helyén legyen.
>
> ## Ellenőrző kérdések
>
> 1.  Mit kell a felhasználónak először észrevennie a fő képernyődön, és mit mutat a hunyorításos próba?
> 2.  Mely elemek tűnnek indokolatlanul egyformán fontosnak a terveden?
> 3.  Önmagában is érthető a fő gombod felirata?
> 4.  Melyik információt helyezted túl messze a hozzá tartozó döntéstől?
>
> 
>
> Jegyzetek
>
> 
>
> **Források és továbbolvasás**
>
> - [F-Shaped Pattern of Reading on the Web (Nielsen Norman Group)](https://www.nngroup.com/articles/f-shaped-pattern-reading-web-content/) – angolul.
> - Kinneret Yifrah: *Microcopy: The Complete Guide* (2. kiadás, 2019). Gyakorlati kézikönyv a felületi szövegekről, angolul.
>
> **Egyszerűsítések és korlátok**
>
> - A pénztároldal példája kitalált. A Gestalt-elvek közül a lecke csak hármat mutat be; a teljes lista ennél hosszabb.
>
> 
>
>

### Szín, tipográfia és rács

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/06/06-03-color-typography-and-grid/

##### Célok

A lecke végére a színeket szerepek szerint tudod rendszerbe szervezni, olvasható tipográfiai skálát tudsz összeállítani, és rácsra (gridre) tudod építeni egy képernyő elrendezését. Érted, hogy a vizuális rendszer azért kell, hogy a hierarchia következetes és fenntartható legyen, nem azért, hogy díszítsen.

##### Miért kell vizuális rendszer?

Az előző leckében láttad, hogy a hierarchia méretből, súlyból, színből és térközből épül fel. Ha ezeket képernyőnként, „érzésre” választod, minden nézetben kicsit más lesz a címek mérete, a gombok színe és az elemek közötti távolság. A felhasználó ezt talán nem tudatosan veszi észre, de a felület bizonytalanabbá válik: nem tudja, hogy két eltérő árnyalatú gomb ugyanazt jelenti-e.

A vizuális rendszer néhány előre meghozott döntés: milyen színek vannak, milyen szerepben; milyen szövegméretek; milyen térközök; milyen rácsra épül az elrendezés. Ezeket egyszer kell jól eldönteni, utána csak alkalmazni. A rendszer ezért nemcsak következetességet ad, hanem gyorsítja is a munkát, és a fejlesztővel való együttműködést is egyszerűsíti (9. fejezet).

##### Szín: szerepek, nem árnyalatok

> **Megjegyzés**
>
> Kulcsgondolat

> **Megjegyzés**
>
> A színt ne a megjelenése, hanem a szerepe szerint nevezd el és használd. Nem „kék”, hanem „elsődleges művelet”; nem „piros”, hanem „hiba”. Ha a szerep rögzített, a szín később cserélhető (például sötét módban), a jelentés pedig megmarad.
>
> Egy felület színeit érdemes három csoportba sorolni:
>
> - **Márka- vagy elsődleges szín:** a fő művelet és a kiemelés színe. Akkor erős, ha ritkán használod: ha minden kék, a kék már nem jelzi a fő gombot.
> - **Semleges színek:** a szöveg, a háttér, a keretek és az elválasztók szürke (vagy enyhén színezett) skálája, a világostól a sötétig, jellemzően 5–9 árnyalat. A felület legnagyobb része ezekből áll.
> - **Jelentést hordozó (szemantikus) színek:** siker, figyelmeztetés, hiba, információ. Ezek jelentése a felhasználók számára megszokott (a zöld rendben, a piros hiba), ezért ne használd őket díszítésre.
>
> Az árnyalatok előállításához hasznos a **HSL** színmegadás (hue, saturation, lightness: színezet, telítettség, világosság). Ha a színezetet rögzíted, és csak a világosságot változtatod, egyetlen alapszínből következetes, világostól sötétig terjedő skálát kapsz.
>
> Minden szöveg–háttér párosítást ellenőrizz a 3. fejezetben tanult kontrasztkövetelményekkel (normál szöveg 4,5 : 1, nagy szöveg és felületi elem 3 : 1), és ne felejtsd el: a szín sosem lehet az egyetlen jelzés.
>
> ### Sötét mód
>
> Sok felhasználó a rendszer sötét témáját használja. A sötét mód nem a színek egyszerű megfordítása. A tiszta fekete háttéren a tiszta fehér szöveg sokaknak vibrál, ezért jellemzően sötétszürke háttér és törtfehér szöveg a jó párosítás; a telített márkaszínek sötét háttéren túl erősek lehetnek, ezért világosabb, kevésbé telített változat kell belőlük. Ha a színeket szerepek szerint nevezted el, a sötét mód „csak” egy másik értékkészlet ugyanazokhoz a szerepekhez. A Figma ezt **változókkal és módokkal** (variables, modes) támogatja, ezt a 8. fejezet gyakorlatában használod.
>
> ## Tipográfia: betűtípus, skála, olvashatóság
>
> A **tipográfia** a szöveg formájának és rendszerének tudatos használata. Egy felületen három döntés a legfontosabb.
>
> **Betűtípus.** Felületekre általában egy jól olvasható, sokféle vastagságban elérhető talpatlan (sans-serif) betűt választanak; hosszabb olvasnivalóhoz a talpas (serif) betű is jó lehet. Egy, legfeljebb két betűcsalád elég; a hierarchiát a méret és a vastagság adja, nem a betűtípusok sokasága. Ellenőrizd, hogy a betűtípus tartalmazza-e a magyar ékezetes betűket, köztük az ő-t és az ű-t: ez nem minden betűtípusnál magától értetődő.
>
> **Típusskála.** A szövegméreteket ne egyenként válaszd, hanem egy skálából: néhány előre meghatározott méret (például 14, 16, 20, 24, 32), mindegyikhez szerep (segédszöveg, törzsszöveg, alcím, cím, főcím). Gyakori módszer, hogy a lépések egy állandó arányban nőnek (például minden lépés 1,25-szöröse az előzőnek); így a méretek harmonikusan különböznek. A szerepeket érdemes a HTML-címsorszintekhez (H1, H2…) igazítani, mert a fejlesztés is ezekben gondolkodik.
>
> **Olvashatóság.** Néhány bevált szabály:
>
> - a törzsszöveg mobilon se legyen 16 képpontnál kisebb;
> - a sorköz (line height) törzsszövegnél a betűméret kb. 1,4–1,6-szorosa;
> - az ideális sorhossz a hagyományos tipográfiai ajánlás szerint kb. 45–75 karakter; ennél hosszabb sorban az olvasó nehezen találja meg a következő sor elejét;
> - kerüld a hosszú, csupa nagybetűs és a sorkizárt szöveget a képernyőn, mert nehezebben olvasható.
>
> ## Rács: oszlopok, közök, margók
>
> A **rácsrendszer** (grid) láthatatlan segédvonalak rendszere, amelyre az elemek igazodnak. Három része van:
>
> - **oszlopok** (columns): a tartalom függőleges sávjai;
> - **közök** (gutters): az oszlopok közötti állandó távolság;
> - **margók** (margins): a rács és a képernyő széle közötti távolság.
>
> Gyakori beállítás az asztali nézetben a 12 oszlopos rács (a 12 osztható 2-vel, 3-mal, 4-gyel és 6-tal, ezért sokféle elrendezést enged), tableten 8, mobilon 4 oszlop. Az elemek egy vagy több oszlopot foglalnak el: egy hírkártya asztalon 4 oszlopot (soronként három kártya), tableten 4-et a 8-ból (kettő), mobilon mind a 4-et (egy).
>
> A rács mellett a **térközrendszer** adja a függőleges ritmust. Egy alapegység (gyakran 8 képpont) többszörösei (4, 8, 16, 24, 32, 48) között választasz: kisebb távolság a szorosan összetartozó elemek közé (címke és mező), nagyobb a csoportok közé. Ez a közelség Gestalt-elvét teszi következetessé.
>
> ```
> flowchart LR
>     A["Döntések<br>(szín, betű, térköz, rács)"] --> B["Stílusok és változók<br>a tervezőeszközben"]
>     B --> C["Komponensek<br>(6.4, 9. fejezet)"]
>     C --> D["Képernyők"]
>     B -.->|"átadás"| E["Kód: CSS-változók,<br>design tokenek"]
> ```
>
> Az ábra azt mutatja, hova vezetnek ezek a döntések: a tervezőeszköz stílusaiba és változóiba, onnan a komponensekbe és a képernyőkre, az átadásnál pedig a kódba is. A szaggatott ág a 9. fejezet témája.
>
> ## Példa: egy hírportál cikkoldala
>
> Egy regionális hírportál cikkoldala az évek során „rétegesen” épült: hétféle szövegméret, négyféle kék a linkekhez, a hosszú cikkek asztalon a teljes képernyőszélességre futnak ki, a szerző neve és a megjelenés ideje pedig ugyanakkora és ugyanolyan színű, mint a cikk szövege.
>
> A javított vizuális rendszer:
>
> - **Szín:** egy elsődleges szín (a linkek és a fő gombok), egy hét árnyalatú semleges skála, és szemantikus színek (a „Friss” címke és a hibaüzenetek). A négy kékből egy marad, a látogatott link pedig egy sötétebb árnyalatot kap.
> - **Tipográfia:** a címek egy talpas betűcsalád félkövér változatával, a törzsszöveg egy talpatlan betűvel; ötlépcsős skála (14, 16, 20, 28, 36), 18 képpontos törzsszöveg 1,6-os sorközzel. A szerző és a dátum a 14-es segédszöveg-stílust kapja, sötétszürkével, így elválik a cikk szövegétől, de 4,5 : 1 feletti kontraszttal olvasható marad.
> - **Rács:** asztalon 12 oszlop, a cikk szövege a középső 8 oszlopot foglalja el, így a sorhossz kb. 70 karakter; a jobb oldali 4 oszlopban a kapcsolódó cikkek. Mobilon 4 oszlop, a kapcsolódó cikkek a szöveg után következnek.
>
> Az eredmény nem „szebb” ízlés szerint, hanem rendezettebb: az olvasó egy pillantással látja, mi a cím, ki írta és mikor, a hosszú szöveg pedig könnyebben olvasható.
>
> ## Gyakori tévhitek
>
> | Állítás | Pontosítás |
> |----|----|
> | „Minél több szín, annál élénkebb a felület.” | A sok szín elveszi a kiemelés erejét; a márkaszín ritkán használva hat. |
> | „A sötét mód a színek megfordítása.” | Saját értékkészlet kell hozzá, de ugyanazokhoz a szerepekhez. |
> | „A rács korlátozza a kreativitást.” | A rács teszi lehetővé, hogy a szándékos eltérés látható legyen. |
> | „A betűtípus választása ízlés kérdése.” | Az olvashatóság, a nyelvi támogatás (például a magyar ékezetek) és a szerepek száma mérhető szempontok. |
>
> ## Röviden
>
> - A színeket szerepek szerint nevezd el és használd (elsődleges, semleges, szemantikus); a kontrasztot mindig ellenőrizd, a sötét mód ugyanazokhoz a szerepekhez másik értékkészlet.
> - A tipográfia egy-két betűcsaládból és egy méretskálából áll; az olvashatóság alapja a megfelelő betűméret, sorköz és sorhossz.
> - A rács (oszlopok, közök, margók) és az alapegységre épülő térközrendszer következetes elrendezést ad a különböző képernyőméreteken.
>
> ## Ellenőrző kérdések
>
> 1.  Miért jobb a színeket szerepük szerint elnevezni, mint a megjelenésük szerint?
> 2.  Hogyan ellenőriznéd, hogy egy hosszú cikk sorhossza és sorköze olvasható-e?
> 3.  Miért népszerű a 12 oszlopos rács, és mi változik belőle mobilon?
> 4.  Melyik vizuális döntésed született eddig „érzésre” a projektedben, és milyen szabályra cserélnéd?
>
> 
>
> Jegyzetek
>
> 
>
> **Források és továbbolvasás**
>
> - Robert Bringhurst: *The Elements of Typographic Style* (4. kiadás, 2012) – a 45–75 karakteres sorhossz-ajánlás forrása, angolul.
> - [Material Design 3 – Layout és Typography](https://m3.material.io/) – a Google tervezési rendszerének rács- és tipográfiai irányelvei, angolul.
> - [Apple Human Interface Guidelines](https://developer.apple.com/design/human-interface-guidelines/) – az Apple platformjainak irányelvei, angolul.
>
> **Egyszerűsítések és korlátok**
>
> - A számértékek (16 képpontos törzsszöveg, 1,4–1,6-os sorköz, 12/8/4 oszlop, 8 képpontos alapegység) bevált kiindulópontok, nem szabványok; a platformok irányelvei eltérhetnek.
> - A hírportál példája kitalált.
>
> 
>
>

### Komponensek és reszponzív állapotok

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/06/06-04-components-and-responsive-states/

##### Célok

A lecke végére érted, hogy a komponens ismétlődő szereppel és szabályokkal bíró felületi egység, nem csak másolható grafikai doboz. Egy komponens lényeges állapotait, szélsőséges tartalmát és egy képernyő reszponzív viselkedését a feladat szempontjából meg tudod tervezni.

##### Miért gondolkodunk komponensekben?

Ha egy projektben tíz képernyőn szerepel a „Kosárba” gomb, és mindegyiket külön rajzoltad meg, két baj van. Az egyik: ha módosítani akarod, tízszer kell megtenned. A másik, a súlyosabb: a tíz gomb apró eltérésekkel készül, és a felhasználó nem tudja, hogy ugyanazt jelentik-e. A komponensszemlélet azt kéri, hogy az ismétlődő elemet **egyszer** gondold végig, és rögzítsd a szabályait.

Ez a gondolkodás a fejlesztésből is ismerős. Egy programban sem másoljuk be tízszer ugyanazt a kódrészletet, hanem függvényt írunk, és paraméterekkel hívjuk meg. A mai felületi keretrendszerek (például React vagy Vue) is komponensekből építik fel a felületet. Ha a terv és a kód ugyanazokban a komponensekben gondolkodik, sokkal kevesebb lesz az eltérés a kettő között (9. fejezet).

##### Mi a komponens?

> **Megjegyzés**
>
> Kulcsgondolat

> **Megjegyzés**
>
> Komponens lehet gomb, keresőmező, termékkártya, értesítés vagy dátumválasztó. Akkor érdemes komponensként kezelni, ha ugyanazt a célt több helyen, következetes szabályokkal szolgálja. Egy jó komponenshez nemcsak alapállapot tartozik: tudni kell, mi történik fókuszban, kiválasztva, tiltva, betöltéskor, hibánál vagy hosszú szöveggel.
>
> A **komponens** ismétlődő szerepű, dokumentált viselkedésű felületi egység. Az ismétlés nem öncél. Ha két kártya más feladatot támogat, nem kell erőltetni az azonos formát. Ha viszont egy „Kosárba” gomb három helyen más következményt jelez, a felhasználó nem tudja használni a korábbi tudását.
>
> Egy komponens általában **részekből** áll. Egy webáruház termékkártyája például: kép, terméknév, ár, értékelés, készletinformáció és gomb. A tervező dönti el, melyik rész kötelező, melyik opcionális, és mi történik, ha hiányzik (nincs kép, nincs még értékelés).
>
> A komponenseket gyakran kisebből nagyobb felé építjük: egy gombból és egy címkéből lesz a kártya, kártyákból a lista, a listából a képernyő. Ezt a gondolkodást Brad Frost **atomi tervezésnek** (atomic design) nevezte el: atomok (gomb, címke), molekulák (keresőmező gombbal), organizmusok (fejléc, terméklista), sablonok és oldalak.
>
> ## Állapotok dokumentálása
>
> A **komponensállapot** a komponens adott helyzethez tartozó megjelenése és működése; a 3. fejezetben tanult UI-állapotok kisebb léptékű megfelelője. Minden kritikus komponenshez készíts állapotlistát:
>
> | Komponens | Tipikus állapotok |
> |----|----|
> | Gomb | alap, rámutatás (hover), fókusz, lenyomott, tiltott, betöltő |
> | Szövegmező | alap, fókusz, kitöltött, hibás, tiltott |
> | Termékkártya | alap, kedvencekhez adva, akciós, nincs készleten, hiányzó kép |
> | Értesítés | információ, siker, figyelmeztetés, hiba |
>
> Ne csak színváltozást tervezz: a változás legyen látható, érthető, és képernyőolvasóval is közvetíthető. Tiltott gombnál mondd el, milyen feltétel hiányzik; hibaállapotnál a javítás módja is legyen világos. A rámutatás (hover) állapot érintőképernyőn nem létezik, ezért fontos információ ne csak ott jelenjen meg.
>
> Gondolj a **szélsőséges tartalomra** is: nagyon hosszú terméknév, hiányzó kép, három különböző címke egyszerre („Új”, „Akciós”, „Utolsó darabok”), ötjegyű ár kedvezményes és eredeti árral együtt, vagy egy idegen nyelvű név, amely fele olyan hosszú vagy kétszer olyan hosszú. A komponens addig jó, amíg ilyenkor sem esik szét. A tervben érdemes ezeket az eseteket egymás mellé tenni, mert a fejlesztő is ezekkel találkozik majd valós adatokkal.
>
> ## Reszponzív viselkedés
>
> A **reszponzív tervezés** a felület feladathoz igazított alkalmazkodása a képernyőhöz és a használati körülményhez. A reszponzivitás nem azt jelenti, hogy az asztali elrendezés kisebb lesz. Kis képernyőn megváltozhat a prioritás, a sorrend, a beviteli mód (érintés az egér helyett) és a rendelkezésre álló figyelem is.
>
> Hasznos módszer a **mobile first** (mobilról kiinduló) szemlélet. Először azt döntsd el, mi az elveszíthetetlen feladat- és információmag a legkisebb képernyőn, majd erre építsd a nagyobb nézet bővítéseit. Ez azért jó, mert rákényszerít a priorizálásra: ami mobilon nem fér el, azt nem dekorációként, hanem tudatos döntésként kell elhelyezni.
>
> A nagyobb elrendezésváltások helyét **töréspontok** (breakpoints) jelölik: azok a képernyőszélességek, ahol az elrendezés érdemben megváltozik, például az előző leckében tanult rács 4 oszlopról 8-ra vagy 12-re vált. Egy tananyagprojekthez általában kettő-három töréspont (mobil, tablet, asztali) elég.
>
> Gyakori reszponzív mintázatok:
>
> - **Egymás alá rendeződés:** a két oszlop mobilon egymás alá kerül.
> - **Összecsukás:** a másodlagos tartalom lenyitható résszé válik.
> - **Átalakulás:** a vízszintes menü alsó fülsávvá vagy hamburgermenüvé alakul.
> - **Áthelyezés:** a nem lényeges elem másodlagos rétegbe kerül; fontos információ közben nem veszhet el.
>
> A nagyítás is reszponzív helyzet: ha 200%-os nagyításnál a tartalom levágódik, vagy egy művelet elérhetetlenné válik, a felület nem felel meg a WCAG követelményének (3. fejezet).
>
> ## Példa: egy webáruház termékkártyája
>
> Egy sportbolt termékkártyája asztali nézetben fotót, terméknevet, rövid leírást, csillagos értékelést, árat, színválasztó pöttyöket és két gombot („Kosárba”, „Kedvencekhez”) tartalmaz, négy kártyát egymás mellett. Mobilon ugyanezt két oszlopban, összenyomva mutatja: a terméknév három sorra törik, a színpöttyök és a két gomb alig érinthető, az ár pedig a kártya aljára csúszik.
>
> A mobilon is elveszíthetetlen mag a feladat szempontjából: a fotó, a terméknév, az ár és az, hogy kapható-e. A javított reszponzív változat ezt tartja meg, a kártya egésze kattintható a termékoldalra, a „Kedvencekhez” egy szív ikonná válik a fotó sarkában (megfelelő érintési mérettel és szöveges alternatívával), a színválasztás és a rövid leírás pedig a termékoldalra kerül. Ez nem tartalomvesztés, hanem feladat szerinti priorizálás: a listában választ, a termékoldalon dönt a vásárló.
>
> A komponens állapotai:
>
> - **alap;**
> - **akciós:** a kedvezményes ár kiemelve, mellette az eredeti ár áthúzva, és szövegesen is jelölve az akciót, hogy ne csak a szín hordozza;
> - **nincs készleten:** a kártya halványabb, de kattintható marad, címke: „Jelenleg nem kapható – értesítést kérek”;
> - **hiányzó kép:** semleges helykitöltő a márka logójával, nem üres fehér doboz;
> - **hosszú név:** legfeljebb két sor, utána levágva, a teljes név a termékoldalon.
>
> ## Gyakori tévhitek
>
> | Állítás | Pontosítás |
> |----|----|
> | „A komponens csak vizuális elem.” | A komponens szerepet, viselkedést és állapotot is hordoz. |
> | „A reszponzivitás a skálázásról szól.” | A prioritás, a sorrend és az interakció is változik. |
> | „Az állapotok a fejlesztő dolga.” | A tervező dönti el, milyen állapot létezik, és mit mutat; a fejlesztő ezt valósítja meg. |
>
> ## Röviden
>
> - A komponens ismétlődő szerepű, dokumentált viselkedésű felületi egység; kisebb komponensekből épülnek a nagyobbak.
> - Minden fontos komponenshez állapotlista és a szélsőséges tartalom vizsgálata kell; a fontos információ ne csak rámutatásra vagy színnel jelenjen meg.
> - A reszponzív tervezésnél mobile first: előbb az elveszíthetetlen feladatmag, aztán a bővítés, töréspontokkal.
>
> ## Ellenőrző kérdések
>
> 1.  Melyik komponens ismétlődik a projektedben, és milyen részekből áll?
> 2.  Melyik állapotát nem tervezted még meg, és mi történne, ha a fejlesztőnek kellene kitalálnia?
> 3.  Mi a fő képernyőd elveszíthetetlen információmagja mobilon?
> 4.  Milyen szélsőséges tartalommal próbálnád ki a komponenseidet?
>
> 
>
> Jegyzetek
>
> 
>
> **Források és továbbolvasás**
>
> - Brad Frost: [Atomic Design](https://atomicdesign.bradfrost.com/), a könyv szabadon olvasható online változata, angolul.
>
> **Egyszerűsítések és korlátok**
>
> - A sportbolt példája kitalált. A töréspontok száma és értéke projektenként eltér.
>
> 
>
>

### Figma – Felület, frame-ek, wireframe és Auto Layout

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/06/06-05-figma-interface-wireframe-auto-layout/

##### Cél

Ismerd meg a Figma alapfelületét, a rétegek, oldalak és frame-ek szerepét, majd építs fel egy funkcionális, alacsony részletességű wireframe-et, és használd az Auto Layoutot a kapcsolódó elemek rendezésére. A gyakorlat végére elkészül a 6. házi feladat wireframe-je.

##### A Figma felülete és alapfogalmai

A **Figma** egy böngészőben és asztali alkalmazásként is futó tervezőeszköz. A felület három fő része:

- **Bal oldali panel:** itt vannak az oldalak (Pages) és a rétegek (Layers). Az oldalak a fájl fejezetei; a rétegek egy oldal elemei.
- **Vászon (canvas):** a végtelen munkaterület, amelyen rajzolsz.
- **Jobb oldali panel (Design / Prototype):** a kijelölt elem tulajdonságai (méret, szín, szöveg, elrendezés).

Az **UI-elem** egy felület használható építőeleme, például gomb, mező, címke vagy ikon. A Figma-fájl **oldalakra (page-ekre)** osztható. Érdemes külön oldalt fenntartani a vázlatoknak, a véglegesebb képernyőknek és az újrahasználható elemeknek. Egy page-en belül a **réteg (layer)** minden önálló elem: szöveg, alakzat, kép vagy más tároló. A beszédes rétegnevek (például „Keresés címkéje”, „Küldés gomb”) a saját későbbi munkádat és a csapattársaid tájékozódását is segítik.

A **frame** olyan tároló, amely egy képernyőt, összefüggő részt vagy komponensállapotot képviselhet. Mobilképernyőt mindig frame-ben kezdj, mert így beállítható a méret (például a Figma előre beállított telefon-méretei), kezelhető a tartalma, és később prototípushoz is kapcsolható. A **csoport (group)** csak együtt mozgatja az elemeket; nem ugyanaz, mint egy képernyő vagy elrendezési rendszer. Ha egy elem egy másikon belül van, köztük szülő–gyerek kapcsolat jön létre: a külső frame a szülő, a benne lévő címke vagy ikon a gyerek.

##### Auto Layout

Az **Auto Layout** a frame-en belüli elemek szabályalapú elrendezése. Megadhatod:

- az **irányt:** függőleges vagy vízszintes sorrend;
- a **térközt (gap)** az elemek között és a **belső margót (padding)** a keret és a tartalom között;
- az **igazítást:** balra, középre, jobbra;
- a **méretezési viselkedést:** az elem **tartalomhoz igazodik (Hug contents)**, kitölti a rendelkezésre álló helyet **(Fill container)**, vagy **fix méretű (Fixed)**.

Ez különösen fontos akadálymentes felületen: a hosszabb címke, nagyobb betűméret vagy hibaüzenet ne fedjen el más tartalmat, hanem a keret növekedjen vele. Az Auto Layout nem javítja meg automatikusan a rossz információs hierarchiát, de segít a jó szerkezetet következetesen megőrizni.

##### Feladat: a 6. házi feladat wireframe-je

###### 1. Előkészítés

1.  **Hozz létre új Figma-fájlt,** nevezd el, és hozz létre oldalakat: „Wireframe”, „Jegyzetek”.
2.  **Nyiss mobil-méretű frame-et** (például az iPhone-hoz tartozó előre beállított méretekből), és nevezd el a flow lépése szerint (például „01 – Esemény lista”).

###### 2. Építés egyszerű formákból

3.  **Rajzolj téglalapokat és szövegeket** a képernyő rétegeinek megfelelően (cím, kártyák, fő gomb). Ne használj színt; legfeljebb három szürke árnyalatot.
4.  **Használj valódi szöveget** a gombokon, címkéken és hibaüzeneteken.
5.  **Nevezd el a rétegeket** beszédesen (például „Eseménykártya”, „Ár”, „Jelentkezés gomb”).

###### 3. Auto Layout

6.  **Jelölj ki egy összetartozó csoportot** (például a kártya elemeit), és adj rá Auto Layoutot (jelölés és az Auto Layout hozzáadása). Állítsd be az irányt, a térközt és a belső margót.
7.  **Próbáld ki a viselkedést:** hosszabbítsd meg a cím szövegét; a keret nőjön vele. Állítsd át a szélességet „Fill container” értékre, és nézd meg, mi történik.
8.  **Ismételd meg a kártyán, majd a listán:** a kártyák listája is legyen egy Auto Layout, hogy új kártya hozzáadásakor automatikusan rendeződjenek.

###### 4. A flow képernyői és állapotai

9.  **Készítsd el a 3–5 képernyőt** a flow lépései szerint: lista, esemény részletei, jelentkezés, visszaigazolás.
10. **Dolgozz ki legalább két állapotot** (például hiba az űrlapon, üres lista), és nevezd el a frame-et ennek megfelelően.
11. **Kösd össze a képernyőket** a flow szerint: tegyél mellé nyilakat vagy hivatkozásokat a „Jegyzetek” oldalon; a kattintható kapcsolatot a prototípus-leckében (7. fejezet) tanuljuk.
12. **Készíts egy nagyobb képernyős változatot** a fő képernyőről, hogy lásd, mit jelent a reszponzív átalakítás.

###### 5. Annotációk

13. **Írj annotációt** a komplex elemekhez: feltételezés vagy viselkedés („Csak a szabad időpontok választhatók”).
14. **Oszd meg a fájlt** az oktatóval (megtekintési jog elég).

##### Ellenőrzőlista

- Minden képernyő frame-ben van, a rétegek beszédes nevűek.
- Nincs végleges szín, fotó, dekoratív ikon.
- Az összetartozó elemek Auto Layoutban vannak, és a hosszabb szöveg nem töri szét az elrendezést.
- Legalább két kritikus állapot kidolgozva.
- A mobil és a nagyobb képernyős változat is látható.

##### Tanulási források

- [Design your first button](https://help.figma.com/hc/en-us/articles/14078912322199-Design-your-first-button) – Figma Learn
- [Parent, child, and sibling relationships](https://help.figma.com/hc/en-us/articles/360039959014-Parent-child-and-sibling-relationships) – Figma Learn
- [Guide to auto layout](https://help.figma.com/hc/en-us/articles/360040451373-Guide-to-auto-layout) – Figma Learn

> **Megjegyzés**
>
> Jegyzetek

**Források és továbbolvasás**

- A Figma súgólinkjei és a felület elnevezései változhatnak; ha egy hivatkozás nem működik, keress rá a Figma Learn oldalán a témára.

### Házi feladat – Low-fidelity wireframe

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/06/06-00-homework/

Készíts Figma-fájlban low-fidelity drótvázakat a fő feladat és a navigáció bemutatására. Ebben a szakaszban a szerkezet, az elrendezés és a tartalmi hierarchia a fontos, nem a vizuális stílus. Az 5. házi feladat sitemapjére és flow-jára építs.

##### Leadandó

- megosztható Figma-link;
- legalább 3–5, a fő flow-hoz kapcsolódó képernyő, köztük a fő döntési képernyő és a visszaigazolás;
- legalább két kritikus állapot kidolgozva (például hiba és üres állapot), a flow kivételes ágaiból;
- fekete-fehér, egyszerű formákból és tartalmi helykitöltőkből álló wireframe-ek, Auto Layouttal rendezve;
- jelölt kapcsolatok a képernyők között (nyilak vagy hivatkozások a flow-ra);
- annotációk a komplex elemekhez (feltételezések, viselkedés);
- egy mobil és egy nagyobb képernyős változat legalább a fő képernyőről;
- rövid megjegyzés a layout logikájáról, a fő műveletről és a tartalmi hierarchiáról.

##### Értékelési szempontok

- Minden képernyő világossá teszi, mit tehet ott a felhasználó, és mi történik ezután.
- A hierarchia a fő feladatot emeli ki, nem mindent egyformán.
- A rétegek és frame-ek nevei követhetők, az Auto Layout használata indokolt.
- Nincsenek végleges színek, fényképek vagy dekoratív ikonok.

---

## 7. fejezet — Interakció és prototípus

### Interakció és prototípus

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/07/07-00-overview/

A prototípus a feladatfolyam próbálható modellje, nem a kész termék utánzata. A fejezet az interakciós mintákat és az affordanciát, a prototípushűséget és a forgatókönyveket, valamint a mikrointerakciókat és az átmeneteket kapcsolja össze. A gyakorlati lecke a wireframe-eket kattintható Figma-prototípussá alakítja.

- [Interakciós minták, affordanciák és jelzők](https://pte-mik.github.io/info/ux-ui-hu/content/07/07-01-interaction-patterns-and-affordances/)
- [Prototípushűség és forgatókönyv](https://pte-mik.github.io/info/ux-ui-hu/content/07/07-02-fidelity-and-scenarios/)
- [Mikrointerakciók és átmenetek](https://pte-mik.github.io/info/ux-ui-hu/content/07/07-03-microinteractions-and-transitions/)
- [Figma – Prototípus és interakciók](https://pte-mik.github.io/info/ux-ui-hu/content/07/07-04-figma-prototyping/)

### Interakciós minták, affordanciák és jelzők

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/07/07-01-interaction-patterns-and-affordances/

##### Célok

A lecke végére fel tudod ismerni, hogy egy felületi elem megjelenése, felirata és viselkedése együtt jelzi a használat módját. Különbséget teszel affordancia és signifier (jelző) között, tudatosan választasz ismert interakciós mintát, és meg tudod indokolni, mikor segíti és mikor akadályozza a felhasználó célját egy megszokottól eltérő megoldás.

##### Miért kell az interakciót külön tervezni?

A wireframe megmutatja, mi hol van. Az interakciótervezés azt kérdezi, **mi történik, amikor a felhasználó csinál valamit**. Egy gombnak lenyomás közben, után és sikertelen művelet esetén is van viselkedése. Ezek a viselkedések határozzák meg, hogy a felhasználó bízik-e a rendszerben, vagy kételkedik benne.

Az **interakciótervezés** (interaction design) az a terület, amely a felhasználó és a rendszer közötti műveletek és válaszok kialakításával foglalkozik. Egy statikus képernyőterven ezek nem látszanak, ezért külön kell gondolni rájuk, és a prototípusban (7.2) ki is kell próbálni őket.

##### Affordancia és signifier

Két fogalmat gyakran összekevernek, pedig más a jelentésük. Donald Norman *The Design of Everyday Things* című könyve nyomán:

- Az **affordancia** a tárgy által kínált használati lehetőség, a tárgy és a használó viszonyából. Egy kilincs lenyomható, egy gomb megnyomható, egy csúszka elhúzható. Ugyanaz a tárgy a felnőttnek és a kisgyereknek más lehetőséget kínál.
- A **signifier** (jelző) az a jel, amely megmutatja, hogy a lehetőség ott van, és hogyan használható. Az ajtón a „Húzd” felirat, a gombon a kitöltött háttér és a felirat, a mezőben a keret és a villogó kurzor mind jelzők.

Norman híres példája a rossz ajtó: egy ajtó, amelynek mindkét oldalán ugyanolyan fogantyú van, „húzásra” jelez, pedig az egyik oldalon tolni kell. Az ajtón ilyenkor egy „Tolja” feliratú cetli jelenik meg, ami azt mutatja, hogy a tervezés elvétette a jelzőt.

> **Megjegyzés**
>
> Kulcsgondolat

> **Megjegyzés**
>
> A digitális felületen a képernyő síkja nem „kínál” fizikai műveleteket; a tervező jelzőkkel (forma, felirat, elhelyezés, visszajelzés) mutatja meg, mit lehet tenni. Ha a jelző és a tényleges viselkedés eltér, a felhasználó találgat: egy dekoratív kártya kattinthatónak látszik, de nem az, vagy egy fontos művelet felirat nélküli ikon mögé kerül.
>
> Nem kell minden elemet nagy, árnyékos gombnak rajzolni. A lényeg az, hogy a jelentés és a viselkedés egyezzen. A „Részletek” link navigál; a „Rendelés leadása” gomb állapotváltozást indít. Ha ez felcserélődik, az nem csak vizuális következetlenség: billentyűzettel és segítő technológiával is hibás elvárást teremt, mert a képernyőolvasó a linket és a gombot másként jelenti be, és a felhasználó másként kezeli őket.
>
> ### Néhány gyakori jelző
>
> | Jelző | Mit üzen? | Mire figyelj? |
> |----|----|----|
> | Kitöltött, kontrasztos téglalap felirattal | „Itt kattints” (fő művelet) | A fő gomb legyen egyedi a képernyőn |
> | Aláhúzott vagy színes szöveg | „Hivatkozás” | Ne jelölj így mást, ami nem link |
> | Lefelé mutató nyíl | „Lenyitható” | A nyíl forduljon meg, ha nyitva van |
> | Halványított elem | „Most nem elérhető” | Magyarázd meg, miért (3. fejezet) |
> | Fókuszkeret | „Ez van kiválasztva” | Mindig látható legyen |
> | Három pont (…) | „További műveletek” | A legfontosabb műveletet ne rejtsd ide |
>
> ## Ismert minták és újítás
>
> Az **interakciós minta** ismétlődő, a felhasználók számára ismerős megoldási forma. Az ismert minták csökkentik a tanulás költségét; ezt fogalmazza meg a 3. fejezetben megismert Jakob törvénye. A keresőmezőt, a visszalépést, a bezárást vagy az űrlap elküldését a felhasználók sok rendszerből ismerik.
>
> Nem tilos eltérni tőlük, de az eltérésnek világos, nagyobb előnnyel kell járnia. Egy kreatív menümozgás nem jó, ha közben elrejti, hol a fő navigáció; egy újszerű gesztus nem jó, ha nincs látható alternatívája.
>
> A mintát a feladathoz válaszd, ne vakon. A törlésnél más megerősítés kell, mint egy szűrő módosításánál, mert más a következmény. A túl sok megerősítő ablak **riasztási vakságot** okoz: a felhasználó automatikusan az „Igen”-re kattint, és a biztonsági lépés elveszíti az értékét. Jobb megoldás sokszor a **visszavonás** (undo): „Áthelyezve a kukába. Visszavonás.” A felhasználó gyorsan dolgozhat, de megmarad a biztonsági háló. Megerősítő ablakot azokhoz a műveletekhez érdemes tartogatni, amelyek valóban visszafordíthatatlanok (egy fiók végleges törlése, egy banki átutalás), és ott se „Biztos vagy benne?” legyen a kérdés, hanem a következmény megnevezése: „A 12 fájl véglegesen törlődik, és nem állítható vissza.”
>
> ### Gyakori interakciós minták
>
> - **Kijelölés és szűrés:** jelölőnégyzet, rádiógomb, csúszka, szűrőcsoport.
> - **Űrlap:** mezők, ellenőrzés, hibaüzenetek (3. fejezet).
> - **Navigáció:** menü, fülek, kenyérmorzsa (5. fejezet).
> - **Felugró elem:** modális ablak, eszköztipp (tooltip), helyi menü; mindegyiknek kell egy egyértelmű bezárási módja.
> - **Lista és részletek:** a listaelemre kattintva részletoldal vagy lenyíló rész.
> - **Húzás és ejtés** (drag and drop): csak ott, ahol van billentyűzetes vagy gombos alternatíva.
>
> ## Visszajelzés az interakció közben
>
> Az **állapotváltozás** a rendszer vagy a felület értelmezhető módosulása egy interakció után. A **visszajelzés** a rendszer válasza a felhasználó műveletére. Minden műveletnek legyen érzékelhető válasza: kattintáskor, kiválasztáskor, húzás közben vagy hosszabb műveletnél a felhasználó tudja, hogy a rendszer fogadta a szándékát. A visszajelzés ne csak animáció legyen: a tartalmi állapotváltozást is jelezze.
>
> Az interakció három pillanata, amelyet érdemes külön végiggondolni:
>
> 1.  **Előtte:** a jelző mutatja, hogy az elem használható (alapállapot, rámutatás, fókusz).
> 2.  **Közben:** azonnali jelzés, hogy a rendszer fogadta a műveletet (lenyomott állapot, betöltés).
> 3.  **Utána:** látható eredmény (új állapot, frissült lista, üzenet).
>
> ## Példa: törlés egy levelezőprogramban
>
> Egy webes levelezőprogramban a levelek törlése így működik: a felhasználó kijelöl egy vagy több levelet, a lista fölött megjelenik egy kuka ikon, és rákattintva felugrik egy ablak: „Biztosan törölni szeretné a kijelölt elemeket? Igen / Nem.” A tesztben két probléma derül ki. A kuka ikon csak akkor jelenik meg, ha már van kijelölés, ezért a résztvevők egy része nem tudja, hogyan kell törölni (hiányzó jelző). A megerősítő ablakon pedig mindenki gondolkodás nélkül az „Igen”-re kattint, egy résztvevő viszont rossz levelet jelölt ki, és utána nem találja, hova került.
>
> A javított változat:
>
> - a kijelölés jelölőnégyzetei mindig látszanak (jelző arra, hogy a levelek kijelölhetők), a műveleti sáv pedig mindig ott van, tiltott állapotban, „Jelölj ki leveleket” felirattal;
> - a kuka ikon mellé felirat kerül („Törlés”), mert a kuka mellett a mappába áthelyezés és az archiválás ikonja is hasonlít;
> - a megerősítő ablak helyett a törlés azonnal megtörténik, a képernyő alján pedig megjelenik: „3 levél a kukába került. Visszavonás.”, és a kukából a levelek 30 napig visszaállíthatók;
> - a végleges törlés (a kuka ürítése) viszont megerősítést kér, a következmény megnevezésével.
>
> A változtatás a felhasználót gyorsabbá teszi a gyakori, visszafordítható műveletnél, és megvédi a ritka, visszafordíthatatlannál.
>
> ## Gyakori tévhitek
>
> | Állítás | Pontosítás |
> |----|----|
> | „Ha egy elem szép, a használata magától értetődő.” | A vizuális vonzerő nem azonos az érthető szereppel. |
> | „Az innovációhoz új gesztus kell.” | A jó újítás a feladatot könnyíti, nem indok nélkül tanítja a felhasználót új viselkedésre. |
> | „Az affordancia és a jelző ugyanaz.” | Az affordancia a lehetőség, a jelző a lehetőséget mutató jel; a digitális tervezés főleg a jelzőket alakítja. |
> | „Minden műveletet meg kell erősíttetni.” | A túl sok megerősítés riasztási vakságot okoz; a visszavonás gyakran jobb. |
>
> ## Röviden
>
> - Az affordancia a használati lehetőség, a signifier a lehetőséget jelző jel; digitális felületen a jelzőket tervezzük, és a jelzőnek egyeznie kell a viselkedéssel.
> - Ismert mintától csak nagyobb előny esetén térj el; visszafordítható műveletnél a visszavonás többnyire jobb, mint a megerősítő ablak.
> - Minden művelethez tervezz jelzést előtte, közben és utána.
>
> ## Ellenőrző kérdések
>
> 1.  Mi a különbség affordancia és signifier között? Mondj egy-egy digitális példát.
> 2.  Miért okoz riasztási vakságot a sok megerősítő ablak, és mikor indokolt mégis megerősítést kérni?
> 3.  Hol kellene közvetlenebb visszajelzés egy művelet után a projektedben?
> 4.  Melyik jelződ ígér olyan lehetőséget, amely valójában nem létezik?
>
> 
>
> Jegyzetek
>
> 
>
> **Források**
>
> - Donald A. Norman: *The Design of Everyday Things* (átdolgozott kiadás, 2013) – az affordancia és a signifier megkülönböztetése, angolul.
> - [Confirmation Dialogs Can Prevent User Errors (If Not Overused) (Nielsen Norman Group)](https://www.nngroup.com/articles/confirmation-dialog/) – angolul.
>
> **Egyszerűsítések és korlátok**
>
> - A levelezőprogram példája kitalált.
>
> 
>
>

### Prototípushűség és forgatókönyv

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/07/07-02-fidelity-and-scenarios/

##### Célok

A lecke végére a prototípus részletességét a vizsgált kérdéshez tudod igazítani, és olyan forgatókönyvet és feladatot tudsz írni, amely kipróbálhatóvá teszi a tervet anélkül, hogy előre elárulná a megoldást.

##### Miért építünk prototípust?

A wireframe-et a tervező érti, de a felhasználó nem „használja”: nem tud rákattintani, nem látja, mi történik. A prototípus ezt a hiányt pótolja. Ha a felhasználó egy kattintható modellen végigmegy egy feladaton, látjuk, hol téved el, mit ért félre, és hol bizonyul jónak a terv. Mindezt azelőtt, hogy egyetlen sor kód megszületne, ezért olcsón és gyorsan módosíthatunk.

A különbség a költségben óriási. Egy félreérthető lépést a prototípusban egy délután alatt át lehet tervezni; ugyanezt egy kész, élesben futó alkalmazásban fejlesztés, tesztelés, kiadás és a felhasználók átszoktatása árán lehet csak kijavítani.

##### A prototípus kérdésre válaszol

> **Megjegyzés**
>
> Kulcsgondolat

> **Megjegyzés**
>
> A prototípus nem a kész termék kicsinyített másolata, hanem egy hipotézis kipróbálható modellje. A megfelelő hűség attól függ, mit akarunk megtudni. A szerkezet és a navigáció vizsgálatához alacsony részletességű, kattintható vázlat is elég. A szöveg, a bizalom, a márkahang vagy az összetett adatok értelmezésének vizsgálatához valósághűbb tartalom kell. Ne építs olyat, amit a kérdés nem indokol.
>
> A **prototípus** összekapcsolt képernyők olyan modellje, amely egy használati helyzetet szimulál. Nem a technikai működést bizonyítja, hanem azt, hogy a felhasználó érti-e a felületet, és végig tud-e menni a feladaton.
>
> A **prototípushűség** (fidelity) a modell vizuális, tartalmi és interakciós részletessége. Három dimenzióban gondolkodhatsz:
>
> | Dimenzió | Alacsony | Magas |
> |----|----|----|
> | **Vizuális** | Szürke blokkok | Végleges stílus, képek |
> | **Tartalmi** | Helykitöltő szöveg | Valódi szövegek és adatok |
> | **Interakciós** | Csak kattintás képernyők között | Állapotok, átmenetek, űrlapkezelés |
>
> A három dimenzió egymástól függetlenül állítható. Egy teszt, amely egy díjszabás *megértését* vizsgálja, lehet vizuálisan alacsony, de tartalmilag magas hűségű, valódi szövegekkel és számokkal.
>
> ### Mikor milyen hűség?
>
> | Kérdés | Elég hűség |
> |----|----|
> | Jó-e a képernyők sorrendje? | Low-fi, kattintható vázlat |
> | Megtalálják-e a lemondás lehetőségét? | Low-fi vagy mid-fi, valódi címkékkel |
> | Megértik-e a hibaüzenet szövegét? | Valódi szöveg, bármilyen vizuális hűséggel |
> | Bízik-e a felhasználó a fizetési lépésben? | High-fi, valósághű tartalommal |
>
> A túl magas hűségnek is van ára. Egy kidolgozott, színes prototípusnál a résztvevők hajlamosak a látványról beszélni, és ritkábban kritizálják a szerkezetet, mert késznek tűnik; a csapat pedig nehezebben dob ki valamit, amibe sok munkát tett.
>
> ## A prototípus korlátai
>
> A prototípus korlátait dokumentáld. Ha nincs valós keresés, fizetés vagy értesítés, ezt a résztvevőnek nem kell technikai részletként előadni, de neked tudnod kell, mire vonatkozhat és mire nem az eredmény. A korlátok listája a prototípus dokumentációjának része, és a 9. fejezetben az eredmények értelmezésénél is szerepelni fog.
>
> Hasznos szokás, hogy a teszt előtt megnézed: van-e olyan kattintás, amely zsákutcába visz. Ha a résztvevő egy nem bekötött gombra kattint, és semmi sem történik, nem tudod eldönteni, hogy a terv hibás, vagy csak a prototípus hiányos. Ilyenkor egy semleges „Ez a rész most nem érhető el a prototípusban” képernyő segít.
>
> ## Forgatókönyv és feladat
>
> A **forgatókönyv** (scenario) a felhasználói feladat helyzetét és célját leíró keret: ki vagy, mi történt, mi a cél, és milyen korlát számít. A **feladat** ebből adódó konkrét kérés a résztvevőnek. A feladat nem mondja meg a résztvevőnek, hogyan oldja meg.
>
> | Gyenge | Jobb |
> |----|----|
> | „Kattints az »Utalás« menüpontra, és válaszd az azonnali utalást.” | „A lakótársadnak még ma oda kell adnod a rezsi rád eső részét, 180 eurót. Intézd el.” |
> | „Keresd meg a díjtáblázatot.” | „Szeretnéd tudni, mennyibe kerül, ha külföldre utalsz egy barátodnak. Nézz utána.” |
>
> A jó forgatókönyv:
>
> - **valószerű,** a célfelhasználó helyzetéhez illik;
> - **céllal indul,** nem vezérlővel;
> - **annyi háttérinformációt ad, amennyi a döntéshez kell,** de nem többet;
> - **nem nevezi meg a felület elemeit,** és nem használja a felület feliratait.
>
> Előre rögzítsd a kezdőpontot és a siker kritériumát (1. fejezet). A siker lehet egy választás, egy helyesen értelmezett feltétel vagy egy végigvitt folyamat. Ha a résztvevő más, de ésszerű utat választ, azt ne kezeld hibának csak azért, mert nem a tervezett útvonalat követte. A részletes tesztfeladat-írást és a moderálást a 8. fejezetben tanulod; itt a prototípus kipróbálásához szükséges alapokat tisztázzuk.
>
> ## Prototípuskészítés lépései
>
> ```
> flowchart TD
>     A["Vizsgálandó kérdés"] --> B["Forgatókönyv és feladat"]
>     B --> C["A szükséges hűség kiválasztása"]
>     C --> D["Prototípus építése"]
>     D --> E["Kipróbálás és megfigyelés"]
>     E -->|"új kérdés"| A
> ```
>
> A ciklus nem lineáris: a megfigyelés új kérdéseket vet fel, amelyekhez új prototípus vagy új részlet kell.
>
> ## Példa: a mobilbank utalási díjai
>
> Egy bank új mobilalkalmazásában a csapat azt szeretné megtudni, megértik-e az ügyfelek, mikor kell díjat fizetniük egy utalásért (például havi bizonyos számú ingyenes utalás után, vagy külföldre). Az ügyfélszolgálat sok olyan panaszt kap, amelyben az ügyfél utólag lepődik meg a levont díjon.
>
> A kérdés a **megértésről** szól, ezért a prototípus vizuálisan lehet egyszerű, szürke elemekből álló, de tartalmilag magas hűségű: valódi összegek, valódi díjszövegek, és az utalási képernyőn a díj helye pontosan úgy, ahogy élesben lenne. Az interakciós hűség közepes: az utalás végigvihető, de csak három előre megadott esetre (belföldi ingyenes, belföldi díjas, külföldi).
>
> Forgatókönyv: „Ebben a hónapban már sokat utaltál. A lakótársadnak még ma oda kell adnod 180 eurót a rezsiből.” Feladat: „Intézd el, és mondd el, mennyibe került neked.” Sikerkritérium: a résztvevő az utalás elküldése előtt meg tudja mondani, lesz-e díj, és mennyi.
>
> A prototípus ismert korlátja, hogy csak a három előre beállított eset működik, és nincs valós egyenleg. Ezt a csapat feljegyzi, és a feladatokat úgy állítja össze, hogy a résztvevő ne fusson bele a hiányzó részekbe.
>
> ## Gyakori tévhitek
>
> | Állítás | Pontosítás |
> |----|----|
> | „A magas hűség mindig jobb.” | Csak akkor, ha a vizsgálati kérdés megkívánja; különben drága, és félrevezetően késznek tűnik. |
> | „Ha a résztvevő elakad, az ő hibája.” | A teszt éppen azt mutatja meg, hol nem elég világos a modell vagy a feladat. |
> | „A prototípus a kész termék kicsinyített változata.” | A prototípus egy kérdés eszköze, nem termék. |
>
> ## Röviden
>
> - A prototípus összekapcsolt képernyők modellje, amely egy kérdésre válaszol; a hűség három dimenziója (vizuális, tartalmi, interakciós) függetlenül állítható.
> - A forgatókönyv helyzetet és célt ad, a feladat a résztvevőnek szóló kérés; egyik sem árulja el a megoldást.
> - A prototípus korlátait jegyezd fel, hogy az eredmény helyesen értelmezhető legyen.
>
> ## Ellenőrző kérdések
>
> 1.  Milyen kérdéshez elég a low-fi prototípusod, és mihez kellene valósághűbb tartalom?
> 2.  Miért lehet hátrányos, ha egy korai prototípus túl kidolgozottnak tűnik?
> 3.  Elárulja-e a feladatutasításod a megoldás nevét vagy helyét? Írd át, ha igen.
> 4.  Mi a prototípusod ismert korlátja, és hogyan kerülöd el, hogy a résztvevő belefusson?
>
> 
>
> Jegyzetek
>
> 
>
> **Egyszerűsítések és korlátok**
>
> - A banki példa kitalált, a díjszabás nem egyetlen valós bank feltételeit tükrözi.
>
> 
>
>

### Mikrointerakciók és átmenetek

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/07/07-03-microinteractions-and-transitions/

##### Célok

A lecke végére meg tudod különböztetni a feladatot segítő mikrointerakciót a puszta dekorációtól. Tudatosan megtervezed, mit jelez egy átmenet, mennyi ideig tart, és hogyan marad kezelhető a mozgásra érzékeny vagy a figyelmükben korlátozott felhasználók számára is.

##### Miért számítanak a „kis” dolgok?

A felhasználó bizalma gyakran apró jelzésekből áll össze: a gomb „besüllyed” a lenyomáskor, a mező mellett megjelenik egy pipa, a kosár ikonján nő a szám. Ha ezek hiányoznak, a felhasználó nem tudja, megtörtént-e a művelet, és újra kattint, vagy elbizonytalanodik. Ha viszont túl sok és túl látványos van belőlük, lelassítják a munkát, és elvonják a figyelmet.

A mikrointerakciók tervezése ezt a két szélsőséget egyensúlyozza. A jó mikrointerakciót a felhasználó többnyire észre sem veszi tudatosan, csak azt érzi, hogy a felület „válaszol”; a rosszat viszont rögtön észreveszi, mert vagy hiányzik, vagy útban van.

##### Kis visszajelzések, nagy bizonytalanságok

> **Megjegyzés**
>
> Kulcsgondolat

> **Megjegyzés**
>
> A mikrointerakció rövid, egyetlen célhoz kötött visszajelzés: egy mező érvényessége, egy mentés, egy kiválasztás, egy sikeres művelet vagy egy megváltozott mennyiség. Az értéke nem a látványosságban, hanem abban van, hogy a felhasználó érti-e belőle a rendszer állapotát. Egy „Mentve” jelzés, amely röviden megjelenik, miközben az adat láthatóan frissül, csökkenti az ismételt kattintást és a kételyt.
>
> A **mikrointerakció** rövid, egyetlen felhasználói művelethez vagy állapothoz kötött visszajelzés. Dan Saffer leírása szerint négy része van:
>
> 1.  **Kiváltó** (trigger): mi indítja? Kattintás, rámutatás, adatbevitel vagy egy rendszeresemény (például új üzenet érkezik).
> 2.  **Szabályok:** mi történik? Érvényes-e a mező, sikerült-e a mentés?
> 3.  **Visszajelzés:** mit lát vagy hall a felhasználó? Színváltozás, ikon, szöveg, rezgés.
> 4.  **Hurkok és módok:** meddig tart, ismétlődik-e, mikor ér véget?
>
> Példák: a „Mentés” gomb betöltő állapota; a jelszómező erősségjelzője; a „Kedvencekhez” szív kitöltődése; egy dokumentumszerkesztő „Minden módosítás mentve” felirata a fejlécben.
>
> A jó mikrointerakció próbája: **ha kivennéd, a felhasználó kevésbé értené, mi történik?** Ha nem, az dekoráció.
>
> ## Átmenetek
>
> Az **átmenet** két felületi vagy rendszerállapot közötti vizuális változás. Segíthet a változás követésében: például egy termékkártya részleteinek megnyitásakor jelzi, hogy ugyanannak az elemnek a mélyebb nézete érkezik. A szerepei:
>
> - **Folytonosság:** látszik, honnan hova jutottunk (a kártya kinyílik, nem „ugrik” a helyére egy új képernyő).
> - **Figyelemvezetés:** a tekintet a változásra irányul.
> - **Kapcsolat:** látható, hogy két elem összetartozik (a kosárba tett termék képe a kosár ikonja felé mozdul).
>
> Ha azonban túl hosszú, túl gyakori vagy nem hagyható ki, lassítja a rutinfeladatot, és zavaró lehet. A mozgás soha ne legyen a tartalom egyetlen hordozója.
>
> ## Időzítés és vezérlés
>
> A jó átmenet rövid, kiszámítható és arányos a művelettel. Néhány iránymutató:
>
> - **Azonnali válasz:** nagyjából 0,1 másodpercen belül a felhasználó még azonnalinak érzi a választ (Jakob Nielsen válaszidő-határai szerint). Egy gomb lenyomott állapotának ezen belül kell megjelennie.
> - **Megszakítás nélküli gondolkodás:** nagyjából 1 másodperc az a határ, ameddig a felhasználó megszakítás nélkül követi a munkáját; ennél hosszabb várakozásnál jelezni kell, hogy a rendszer dolgozik.
> - **Figyelem megtartása:** nagyjából 10 másodperc után a felhasználó figyelme elkalandozik; ennél hosszabb folyamatnál előrehaladást és becsült időt érdemes mutatni.
> - **Kisebb elemek átmenete:** jellemzően néhány száz ezredmásodperc (nagyságrendileg 100–300 ms). A pontos értékeket a platformok tervezési irányelvei (például a Material Design vagy az Apple Human Interface Guidelines) adják meg; ellenőrizd az aktuális ajánlást, mielőtt számot írsz a tervbe.
>
> Kerüld azokat az animációkat, amelyek alatt nem lehet továbblépni, vagy amelyek minden apró választásnál elvonják a figyelmet.
>
> ### Mozgás és akadálymentesség
>
> A **csökkentett mozgás** (reduced motion) operációs rendszerbeli beállítás, amellyel a felhasználó mérsékli a nem szükséges animációkat. Vannak, akiknek a képernyőn látott mozgás szédülést, hányingert vagy fejfájást okoz, például bizonyos egyensúlyszervi (vesztibuláris) zavarok esetén. A felület tisztelje ezt a beállítást: az animáció helyett egyszerű áttűnés vagy azonnali váltás jelenjen meg. A weben ezt a fejlesztő egy CSS-lekérdezéssel (`prefers-reduced-motion`) tudja figyelembe venni; a tervezőnek azt kell megadnia, mi legyen a mozgás nélküli változat.
>
> A WCAG vonatkozó követelményei:
>
> - a villogó tartalom ne villogjon másodpercenként háromnál többször (2.3.1, A szint), mert rohamot válthat ki;
> - az automatikusan induló, 5 másodpercnél tovább tartó mozgó vagy frissülő tartalom legyen megállítható (2.2.2, A szint);
> - a felhasználói művelet által kiváltott mozgásanimáció legyen kikapcsolható (2.3.3, AAA szint).
>
> A mozgás sosem lehet az egyetlen jelzés: ha a változás csak animációból érthető meg, aki nem látja, vagy kikapcsolta, információ nélkül marad. Az állapotot szövegesen és statikusan is jelezd.
>
> ## Példa: kosárba tétel egy webáruházban
>
> Egy webáruház termékoldalán a „Kosárba” gomb megnyomásakor semmi látható nem történik a gombon; csak a fejlécben, a képernyő jobb felső sarkában, a kosár ikonján lévő szám változik 2-ről 3-ra. Mobilon a fejléc görgetéskor eltűnik, így a változás sokszor nem is látszik. A teszten a résztvevők többször is megnyomják a gombot, és a kosárban három darab ugyanabból a termékből gyűlik össze.
>
> A javított mikrointerakció:
>
> - **kiváltó:** a gomb megnyomása;
> - **szabály:** a termék a kosárba kerül, ha van készleten;
> - **visszajelzés:** a gomb azonnal betöltő állapotba vált, majd felirata „Kosárban ✓” lesz, mellette egy „Kosár megtekintése” link jelenik meg; a kosár ikonja röviden kiemelődik; mobilon a képernyő alján megjelenik egy sáv: „Hozzáadva a kosárhoz. Kosár (3 termék)”;
> - **mód:** ha a felhasználó újra megnyomja, a gomb egy mennyiségválasztóvá alakul („– 1 +”), így a második darab hozzáadása tudatos döntés.
>
> Csökkentett mozgás esetén a kosár ikonjának kiemelése elmarad, a szöveges visszajelzés és a gomb új felirata viszont megmarad. A szöveges állapot így mindenki számára hordozza az információt; az animáció csak a kapcsolatot segít láthatóvá tenni.
>
> ## Gyakori tévhitek
>
> | Állítás | Pontosítás |
> |----|----|
> | „Az animáció modernebbé teszi a felületet.” | Csak akkor hasznos, ha információt ad vagy folytonosságot teremt. |
> | „Minden átmenetet látványosan kell megtervezni.” | A rutinműveleteknél a rövid, kiszámítható átmenet a jó. |
> | „A csökkentett mozgás támogatása extra feladat.” | Az akadálymentes tervezés része, és egyszerű szabályokkal megoldható. |
>
> ## Röviden
>
> - A mikrointerakció egy művelethez kötött, rövid visszajelzés (kiváltó, szabály, visszajelzés, mód); a próbája, hogy nélküle kevésbé értenénk, mi történik.
> - Az átmenet folytonosságot és fókuszt ad, de nem lassíthatja a rutinfeladatot; az időzítést a válaszidő-határokhoz és a platform irányelveihez igazítsd.
> - Tiszteld a csökkentett mozgás beállítását és a villogás szabályait; a mozgás sosem lehet az egyetlen jelzés.
>
> ## Ellenőrző kérdések
>
> 1.  Melyik mikrointerakció csökkentene valódi bizonytalanságot a projektedben, és mi a négy része?
> 2.  Van-e a tervedben olyan mozgás, amely nélkül a felhasználó nem értené a változást? Hogyan pótolnád?
> 3.  Melyik átmenet lassítja inkább a feladatot, mint segíti?
> 4.  Miért nyomták meg többször a résztvevők a „Kosárba” gombot a példában, és mi segített ezen?
>
> 
>
> Jegyzetek
>
> 
>
> **Források**
>
> - Dan Saffer: *Microinteractions* (2013) – a mikrointerakció négy része, angolul.
> - [Response Times: The 3 Important Limits (Nielsen Norman Group)](https://www.nngroup.com/articles/response-times-3-important-limits/) – a 0,1, 1 és 10 másodperces határok, angolul.
> - [WCAG 2.2 gyorsreferencia (W3C)](https://www.w3.org/WAI/WCAG22/quickref/) – a 2.2.2, 2.3.1 és 2.3.3 sikerkritérium.
>
> **Egyszerűsítések és korlátok**
>
> - A webáruház példája kitalált.
>
> 
>
>

### Figma – Prototípus és interakciók

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/07/07-04-figma-prototyping/

##### Cél

Alakítsd a statikus wireframe-eket bejárható prototípussá, és készítsd elő az első kipróbálásra. A prototípus célja nem az, hogy fejlesztett terméknek tűnjön, hanem hogy kipróbálható legyen egy konkrét felhasználói feladat és az ahhoz tartozó visszajelzés. A gyakorlat végére elkészül a 7. házi feladat prototípusa.

##### Hogyan működik a Figma-prototípus?

A Figma Prototype fülén a frame-ek közötti kapcsolatokat definiálod. Egy kapcsolat három részből áll:

- **Trigger (kiváltó esemény):** ami elindítja a változást, például kattintás (On click), rámutatás (While hovering), húzás (On drag) vagy késleltetés (After delay).
- **Akció (action):** mi történik. Leggyakoribb a *Navigate to* (átlépés egy másik frame-re), de van *Open overlay* (felugró réteg), *Swap* (elem cseréje), *Back* (vissza).
- **Átmenet (transition):** hogyan történik. Például *Instant* (azonnal), *Dissolve* (átfedés), *Move in* (becsúszik), *Smart animate* (a közös elemek mozgása folytonos). Az átmenetekről a 7. fejezet mikrointerakciós leckéjében tanultunk; itt a Figma kínálatából választasz.

A **kiindulópont (starting point)** az a frame, ahonnan a prototípus indul; ezt jelölni kell, különben a kipróbáló nem tudja, hol kezdjen. A **flow** a Figmában egy induló pont által meghatározott útvonal; több flow-t is létrehozhatsz egy fájlban (például a fő út és a hibaút).

##### Mit érdemes interaktívvá tenni?

Nem kell mindent. Az, ami a tesztelt feladathoz kell:

- a fő flow lépései (kattintás → következő képernyő);
- a döntési pont (kiválasztás, szűrés);
- legalább egy kivételes állapot (hiba vagy elfogyott hely), úgy, hogy elérhető legyen a prototípusban;
- a sikerállapot (visszaigazolás).

Amit **nem** kell: a nem tesztelt funkciók, a másodlagos menüpontok (ezeknél elég egy üzenet: „Ez a prototípusban nem érhető el”). A korlátokat dokumentáld.

##### Feladat: a 7. házi feladat prototípusa

###### 1. Összekötés

1.  **Nyisd meg a 6. házi wireframe-jét,** és lépj a **Prototype** fülre.
2.  **Állítsd be a kiindulópontot** a flow első frame-jén (Flow starting point).
3.  **Kösd össze az interaktív elemeket:** válaszd ki a gombot vagy kártyát, húzd a kapcsolatot a célframe-re. Állítsd be: *On click → Navigate to*.
4.  **Válassz átmenetet:** a legtöbb lépéshez *Instant* vagy *Dissolve* elég; hozz létre egy *Smart animate* átmenetet ott, ahol két frame közös elemei folytonosan mozdulnak.
5.  **Adj hozzá visszalépést:** a vissza gomb *Back* akcióval működjön.
6.  **Készíts egy kivételes ágat:** a hibás űrlapból (például üres kötelező mező) a hibaállapot frame-re vezess, és onnan vissza a javításhoz.

###### 2. Bejárás és javítás

7.  **Futtasd le (Present mód),** és járd végig a fő flow-t. Ha elakadsz, javíts: hiányzó kapcsolat, rossz irány, félreérthető átmenet.
8.  **Nézd át a jelzőket:** a kattintható elemek úgy néznek ki, mintha kattinthatók lennének? Ha nem, módosítsd a wireframe-et (lásd az affordanciáról szóló leckét).
9.  **Ellenőrizd a hűséget:** elég valódi a szöveg a tesztelendő kérdéshez?

###### 3. Előkészítés a próbára

10. **Írj forgatókönyvet és feladatot** (a 7. fejezet forgatókönyv-leckéje szerint), amely nem árulja el a megoldást. Írj hozzá kezdőpontot és sikerkritériumot.
11. **Jegyezd fel a prototípus korlátait** a fájl „Jegyzetek” oldalán.
12. **Oszd meg a prototípus-linket** megtekintési joggal, és ellenőrizd, hogy a link új ablakban (nem szerkesztőként) elindítja a prototípust.
13. **Próbáld ki** legalább egy másik hallgatóval: add át a forgatókönyvet és a linket, és ne magyarázd a megoldást. Jegyezd fel a megfigyeléseket (idézet, megfigyelés, értelmezés).

##### Ellenőrzőlista

- Van egyértelmű kezdőképernyő és sikerállapot.
- A fő flow végigvihető, legalább egy kivételes állapot elérhető.
- A kattintható elemek úgy néznek ki, mint amik azok.
- A korlátok dokumentálva vannak.
- A próbáról van legalább három megfigyelés.

##### Tanulási források

- [Guide to prototyping in Figma](https://help.figma.com/hc/en-us/articles/360040314193-Guide-to-prototyping-in-Figma) – Figma Learn

> **Megjegyzés**
>
> Jegyzetek

**Források és továbbolvasás**

- A Figma felületének elnevezései változhatnak; a súgó aktuális szövegét érdemes ellenőrizni.

### Házi feladat – Kattintható prototípus és első visszajelzés

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/07/07-00-homework/

Kapcsold össze a wireframe-eket kattintható Figma-prototípussá, amelyen végigvihető a kiválasztott fő feladat. Ezután próbáltasd ki legalább egy másik hallgatóval: ne vezesd végig szóban, inkább figyeld meg, hol bizonytalanodik el. A strukturált használhatósági tesztelést a 8. fejezetben tanuljuk; ez az első, informális próba.

##### Leadandó

- megosztható Figma-prototípus-link;
- egyértelmű kezdőképernyő és sikerállapot;
- a fő flow működő kapcsolatai és szükség szerinti átmenetei;
- legalább egy kivételes állapot elérhető a prototípusban;
- a prototípus ismert korlátainak rövid felsorolása;
- egy forgatókönyv és egy feladat a próbához, a leckében tanult szerkezetben;
- legalább három konkrét visszajelzés vagy megfigyelés (idézet, megfigyelés, értelmezés külön jelölve);
- rövid reflexió: mi volt meglepő, mi volt hasznos, és mit módosítanál.

##### Értékelési szempontok

- A prototípus a fő feladat kipróbálására szolgál, nem minden funkció interaktív.
- A feladat nem árulja el a megoldást.
- A megfigyelések viselkedést írnak le, nem csak véleményt.
- A korlátok jelölve vannak, így a próba eredménye értelmezhető.

---

## 8. fejezet — Használhatósági tesztelés

### Használhatósági tesztelés

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/08/08-00-overview/

Kis számú, jól vezetett tesztből is tanulhatunk, ha megfigyelést gyűjtünk a feladatvégzésről, nem ízléskérdéseket szavaztatunk meg. A fejezet a tesztcélok, a résztvevők, az etika, a feladatok, a moderálás, a mérőszámok és az eredmények súlyosság szerinti priorizálásának szempontjait tárgyalja. A Figma-gyakorlat a tesztelés mellett, párhuzamosan halad: a finomított felületek következetes vizuális nyelvét, a változókra és szövegstílusokra épülő mini UI-irányelvet építi fel.

- [Tesztcél, résztvevő és etika](https://pte-mik.github.io/info/ux-ui-hu/content/08/08-01-goals-participants-and-ethics/)
- [Feladatok, moderálás és mérőszámok](https://pte-mik.github.io/info/ux-ui-hu/content/08/08-02-tasks-moderation-and-metrics/)
- [Leletek, súlyosság és priorizálás](https://pte-mik.github.io/info/ux-ui-hu/content/08/08-03-findings-severity-and-prioritization/)
- [Figma – Változók, stílusok és mini UI-irányelv](https://pte-mik.github.io/info/ux-ui-hu/content/08/08-04-figma-styles-and-ui-guideline/)

### Tesztcél, résztvevő és etika

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/08/08-01-goals-participants-and-ethics/

##### Célok

A lecke végére használhatósági tesztet tudsz tervezni világos tanulási céllal, olyan résztvevőket tudsz választani, akik a vizsgált feladat szempontjából relevánsak, és a tesztet úgy tudod vezetni, hogy a résztvevő biztonsága, ideje és méltósága megmaradjon.

##### Miért külön fejezet a tesztelés?

A korábbi kutatás (2. fejezet) azt vizsgálta, hogyan oldják meg ma a problémát. A használhatósági teszt azt vizsgálja, hogy **a mi megoldásunk működik-e**. Ez más kérdés, más módszert igényel, és más hibákat talál. Egy interjú megmutatja, mi a helyzet és mit szeretnének az emberek; a teszt azt, hogy amit építettünk, azt képesek-e használni. A kettő kiegészíti egymást, de nem helyettesíti.

A kettős gyémántban (1. fejezet) itt vagyunk a második gyémánt szűkülő részén: a kidolgozott megoldást próbáljuk ki valódi emberekkel, hogy kiderüljön, mit kell javítani, mielőtt átadjuk.

##### Mit vizsgál egy használhatósági teszt?

> **Megjegyzés**
>
> Kulcsgondolat

> **Megjegyzés**
>
> A használhatósági teszt nem közvélemény-kutatás, és nem annak ellenőrzése, hogy „tetszik-e” a design. Azt figyeljük meg, hogyan próbál egy ember valószerű célhoz jutni a terven: mit ért, mit vár, hol bizonytalanodik el, milyen kerülőutat választ, és eléri-e a kívánt eredményt.
>
> A **használhatósági teszt** (usability test) a felhasználók feladatvégzésének megfigyelése egy terméken vagy prototípuson. A 7. fejezetben informálisan már kipróbáltad a prototípusodat; a teszt ennek tervezett, strukturált változata. A **használhatósági tesztelés** tágabb terület: a teszt megtervezése, vezetése és értelmezése.
>
> A teszt többféle formában zajlhat:
>
> - **moderált** teszt: a moderátor jelen van (személyesen vagy videóhíváson), feladatokat ad, figyel és visszakérdez;
> - **moderálatlan** teszt: a résztvevő egy online eszközben, egyedül végzi a feladatokat, a képernyőjét és a hangját rögzítik;
> - **gerillateszt:** rövid, informális teszt idegenekkel egy nyilvános helyen (kávézóban, pályaudvaron, egy bevásárlóközpontban), néhány perces feladatokkal.
>
> Egy féléves projekthez a moderált teszt a legtanulságosabb, mert visszakérdezhetsz, és látod a bizonytalanság apró jeleit.
>
> ### Tanulási cél
>
> A teszt előtt fogalmazz meg egy-két tanulási célt. A cél a **probléma és a hipotézis nyelvén** szóljon:
>
> | Típus | Példa | Értékelés |
> |----|----|----|
> | Túl tág | „Teszteljük az appot.” | Nem tudod, melyik megfigyelés miért fontos |
> | Túl szűk | „Megtalálják-e a kék gombot?” | Egy megoldást ellenőriz, nem a feladatot |
> | Jó | „Megértik-e a résztvevők, mennyi idejük van a visszaküldésre, és ki fizeti a postaköltséget?” | Feladat és megértés |
> | Jó | „El tudják-e indítani a visszaküldést külső segítség nélkül?” | Feladat és eredmény |
>
> ## Ki legyen a résztvevő?
>
> Nem kell tökéletesen reprezentatív mintát találni, de a résztvevőnek a feladat szempontjából hasonlítania kell a célfelhasználóra. Ha első alkalommal vásárlóknak tervezel, ne csak olyanokat tesztelj, akik naponta rendelnek online. Ha az eszköz vagy a környezet fontos (például telefonos használat útközben), arra is figyelj.
>
> A résztvevők kiválasztását egy rövid **szűrőkérdőív** (screener) segíti: néhány kérdés, amely eldönti, hogy valaki releváns-e („Vásároltál-e online ruhát az elmúlt fél évben?”, „Küldtél-e már vissza online rendelt terméket?”). Írd le előre azt is, **kit nem** tekintesz relevánsnak. A barátok és a családtagok nagyon udvariasak, és sokat tudnak a projektedről; ha lehet, ne ők legyenek az egyedüli résztvevők, és semmiképp ne olyanok, akik maguk is tervezők vagy fejlesztők.
>
> Kis projektben három-öt releváns résztvevő sok problémát felszínre hozhat, különösen akkor, ha ugyanaz a hiba ismétlődik. A Nielsen Norman Group gyakran idézett ajánlása szerint egy-egy tesztkörben nagyjából öt résztvevő a legjobb ráfordítás–eredmény arány, és inkább több kis kört érdemes futtatni, mint egy nagyot. Ez nem statisztikai bizonyítás. Az eredményt így fogalmazd meg: „a vizsgált öt résztvevőből három elakadt”, ne úgy, hogy „minden felhasználó ezt fogja tenni”.
>
> ## Beleegyezés és biztonság
>
> A **tájékozott beleegyezés** (informed consent) önkéntes hozzájárulás a részvételhez és az adatkezeléshez, miután a résztvevő megértette, mi fog történni. Már rövid tesztnél is mondd el:
>
> - mi fog történni (feladatokat kap, gondolkodhat hangosan);
> - milyen jegyzet vagy felvétel készül, ki látja, meddig őrzöd;
> - hogy a **tervet** teszteled, nem őt;
> - hogy bármikor megállhat, kérdést átugorhat, és ebből semmilyen hátránya nem származik.
>
> Ne kérj éles jelszót, személyes azonosítót, banki adatot vagy olyan információt, amely nem szükséges a feladathoz; a prototípusban használj kitalált adatokat. Felvételt csak egyértelmű engedéllyel készíts, és határozd meg a megőrzés idejét. Ne ígérj olyan jutalmat vagy előnyt, amely nyomást gyakorol a részvételre. A résztvevő visszajelzése értékes, de nem kötelessége „hasznosnak” lenni, vagy pozitív véleményt adni.
>
> Különös figyelem kell, ha a résztvevő **sérülékeny helyzetben** van: idős ember, kiskorú, beteg, vagy olyan, aki függ a szolgáltatótól (például egy szociális szolgáltatás ügyfele, vagy egy munkavállaló a saját munkáltatója tesztjén). Ilyenkor még fontosabb, hogy a részvétel valóban önkéntes legyen, a feladatok ne okozzanak szorongást, és a résztvevő érezze: ha elakad, az a tervet minősíti, nem őt. Kiskorúaknál a szülő hozzájárulása is kell.
>
> ### Rövid beleegyezés-szöveg minta
>
> > „Köszönöm, hogy segítesz! Egy prototípust próbálunk ki, vagyis a **tervet** teszteljük, nem téged. Nincs jó vagy rossz válasz; ha valami nem megy, az nekünk fontos információ. Közben jegyzetelek, felvételt nem készítek, és a jegyzetekben nem szerepel a neved. Bármikor megállhatsz, és ha valamit nem szeretnél megcsinálni, kihagyhatod. Rendben van így?”
>
> ## A teszt szervezése
>
> 1.  **Tanulási cél** (egy vagy kettő).
> 2.  **Résztvevő-leírás**, szűrőkérdések és toborzás.
> 3.  **Feladatok** és forgatókönyv (7. fejezet; a feladatírást a következő lecke részletezi).
> 4.  **Környezet:** hol, milyen eszközön; működik-e a prototípus?
> 5.  **Próbateszt** egy segítővel, hogy kiderüljön, érthetők-e a feladatok, és működik-e a prototípus.
> 6.  **A tesztek** és a jegyzetelés.
> 7.  **Elemzés:** leletek és súlyosság (8.3 lecke).
>
> ## Példa: egy webáruház visszaküldési folyamata
>
> Egy online ruházati bolt a visszaküldés folyamatát tervezte újra, mert az ügyfélszolgálat sok olyan e-mailt kap, amelyben a vásárlók azt kérdezik, hogyan küldhetnek vissza egy terméket, és ki fizeti a postát. A csapat moderált tesztet tervez a mid-fi prototípuson.
>
> - **Tanulási célok:** (1) El tudják-e indítani a visszaküldést külső segítség nélkül? (2) Megértik-e a visszaküldés határidejét és a postaköltség szabályát?
> - **Résztvevők:** öt ember, aki az elmúlt fél évben vásárolt ruhát online; közülük legalább kettő még soha nem küldött vissza terméket. Kizárva: a bolt munkatársai és a csapat ismerősei.
> - **Környezet:** a résztvevő saját telefonja, a prototípus linkje, videóhívás képernyőmegosztással.
> - **Beleegyezés:** a fenti szöveg alapján; a képernyőmegosztást a résztvevő bármikor leállíthatja; a prototípusban kitalált rendelés és cím szerepel.
> - **Próbateszt:** egy kollégával, aki nem ismeri a projektet. Kiderül, hogy az egyik feladat szövege elárulja a „Rendeléseim” menüpont nevét, ezért a csapat átírja.
>
> ## Gyakori tévhitek
>
> | Állítás | Pontosítás |
> |----|----|
> | „A barátaim is elég résztvevők.” | Akkor lehetnek relevánsak, ha a feladat szempontjából hasonló helyzetben vannak; a jóindulat nem helyettesíti a relevanciát. |
> | „Öt tesztből biztos döntés születik.” | Öt teszt erős jelzéseket adhat, de a bizonytalanságot és a minta korlátját dokumentálni kell. |
> | „A beleegyezés csak jogi formalitás.” | A bizalom és a biztonság alapja, amely őszintébb, jobb megfigyelést is lehetővé tesz. |
>
> ## Röviden
>
> - A használhatósági teszt a megoldásunk működését vizsgálja, a korábbi kutatás a problémát; a tanulási cél (egy-kettő) a probléma és a hipotézis nyelvén szól.
> - A résztvevő a feladat szempontjából legyen releváns; a szűrőkérdések segítenek, és kis mintánál is dokumentáld a korlátot.
> - A tájékozott beleegyezés és a biztonság alapfeltétel; a tervet teszteljük, nem a résztvevőt, és a sérülékeny helyzetű résztvevőkre különösen figyelni kell.
>
> ## Ellenőrző kérdések
>
> 1.  Mi az a két konkrét dolog, amit a tesztedből meg szeretnél tudni?
> 2.  Milyen szűrőkérdéssel döntenéd el, hogy valaki releváns résztvevő-e a projektedhez?
> 3.  Milyen adatot nem szabad kérned a tesztben, és mit használsz helyette?
> 4.  Hogyan fogalmaznád meg a minta korlátját a jelentésben?
>
> 
>
> Jegyzetek
>
> 
>
> **Források és továbbolvasás**
>
> - [Why You Only Need to Test with 5 Users (Nielsen Norman Group)](https://www.nngroup.com/articles/why-you-only-need-to-test-with-5-users/) – az öt résztvevős ajánlás és korlátai, angolul.
> - Steve Krug: *Rocket Surgery Made Easy* (2010). Rövid, gyakorlatias útmutató saját használhatósági teszt szervezéséhez, angolul.
>
> **Egyszerűsítések és korlátok**
>
> - A visszaküldési példa kitalált. Az öt résztvevős ajánlás kvalitatív, problémakereső tesztekre vonatkozik, nem mérő vizsgálatokra.
>
> 
>
>

### Feladatok, moderálás és mérőszámok

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/08/08-02-tasks-moderation-and-metrics/

##### Célok

A lecke végére semleges tesztfeladatot és moderátori forgatókönyvet tudsz készíteni. Meg tudod különböztetni a résztvevő viselkedését a saját értelmezésedtől, tudod, mikor kell csendben figyelni, és mikor lehet visszakérdezni úgy, hogy közben nem sugallsz megoldást, és ki tudod választani a kérdéshez illő mérőszámokat.

##### Miért a moderálás a legnehezebb?

Egy teszten a tervezőnek az a legnehezebb, hogy hallgasson. Amikor a résztvevő elakad, a reflex az, hogy segítsünk: „Ott van balra a menü.” Ezzel viszont eltüntetjük az adatot, hiszen a teszt célja éppen az, hogy lássuk, hol akad el valaki segítség nélkül. A valódi termék mellett a tervező nem fog ott ülni, hogy útbaigazítást adjon.

A moderálás tudatos önmegtartóztatás, amelynek szabályai vannak. A jó hír az, hogy ezek a szabályok tanulhatók, és néhány előre megírt mondat sokat segít abban, hogy a pillanat hevében ne essünk ki a szerepből.

##### Feladat, nem útvonal

> **Megjegyzés**
>
> Kulcsgondolat

> **Megjegyzés**
>
> A feladatutasítás rövid, hihető helyzetet ad, de nem nevezi meg a vezérlőket vagy a kívánt kattintási sorrendet. A „Kiderült, hogy a pulóver kicsi. Intézd el, hogy visszakapd az árát.” jó feladat. A „Keresd meg a Visszaküldés menüpontot” már elrejti, hogy a résztvevő magától felismerné-e a lehetőséget.
>
> A **tesztfeladat** konkrét helyzetbe ágyazott, semleges utasítás a megoldás kipróbálásához. A forgatókönyv (7. fejezet) a helyzetet adja, a feladat a kérés. A tesztfeladat nem azonos a user story-val (4. fejezet): a story a tervezés iránya, a tesztfeladat a megfigyelés eszköze.
>
> A jó feladat jellemzői:
>
> - **a cél nyelvén szól** („Intézd el, hogy…”), nem a felület nyelvén („Kattints a Rendeléseim gombra”);
> - **nem tartalmaz árulkodó szót,** amely a felület feliratát elárulja;
> - **annyi háttérinformációt ad, amennyi kell,** de nem többet;
> - **a sikerfeltétele előre rögzített,** hogy utólag ne a kapott eredményhez igazítsd az értékelést.
>
> Egy tesztben általában három-öt feladat elegendő. Kezdd könnyebb, tájékozódó feladattal, majd haladj a fő cél és a kritikus döntések felé. Ne fűzd úgy össze a feladatokat, hogy egy korábbi hiba lehetetlenné tegye a későbbit; ha kell, állítsd vissza a prototípust, vagy adj új kiindulópontot.
>
> ## A moderátor szerepe
>
> A **moderálás** a teszthelyzet vezetése és a résztvevő támogatása a megoldás sugallása nélkül. A moderátor biztonságossá teszi a helyzetet, de nem segít a feladat megoldásában.
>
> Mit tehet a moderátor?
>
> - **Kérheti, hogy a résztvevő gondolkodjon hangosan** (2. fejezet): „Mondd el, mit keresel vagy mit vársz.”
> - **Semlegesen visszakérdezhet:** „Mit gondolsz, mi történne, ha ezt választanád?”, „Mit vártál volna itt?”
> - **Visszatükrözheti a kérdést:** ha a résztvevő azt kérdezi, „Ide kell kattintani?”, a moderátor azt feleli: „Te mit gondolsz?”, vagy: „Mit tennél, ha egyedül lennél?”
> - **Megerősítheti a részvételt, nem a helyes választ:** „Köszönöm, ez nagyon hasznos.”
>
> Mit nem tehet?
>
> - Nem mondja: „Próbáld meg a jobb felső menüt.”
> - Nem magyarázza el, hogyan kellett volna.
> - Nem védi a tervet („Ez azért van így, mert…”).
> - Nem javítja ki a résztvevő hibáját.
>
> Hasonlítsd össze ugyanannak a pillanatnak két változatát:
>
> | Rossz moderálás | Jó moderálás |
> |----|----|
> | R: „Nem találom, hol lehet visszaküldeni.” | R: „Nem találom, hol lehet visszaküldeni.” |
> | M: „A Rendeléseim alatt van, ott a termék mellett.” | M: „Hol számítanál rá?” |
> | R: „Ja, értem.” | R: „Azt hittem, a súgóban lesz, vagy a lap alján.” |
> | *Az adat elveszett.* | *Kiderült a résztvevő elvárása.* |
>
> Az elakadás adat. Ne mentsd meg túl korán a résztvevőt, mert ezzel eltünteted a problémát. Ha a feladat már nem halad, és időkorlát vagy érzelmi feszültség miatt meg kell szakítani, röviden jelöld a pontot, mondd el, hogy ez a tervről ad információt („Ez nekünk nagyon hasznos, itt valószínűleg nem elég világos a terv”), és lépj tovább.
>
> ### Moderátori forgatókönyv
>
> 1.  **Bevezetés:** beleegyezés, a tervet teszteljük, nincs jó vagy rossz válasz.
> 2.  **Bemelegítő kérdés** a résztvevő hátteréről („Mikor vásároltál utoljára online ruhát?”).
> 3.  **Feladatok** egyenként, a forgatókönyv felolvasásával.
> 4.  **Utókérdés feladatonként:** „Milyen volt ez a feladat? Mi volt a legbizonytalanabb pillanat?”
> 5.  **Záró kérdések:** összbenyomás, mi volt a legnehezebb.
> 6.  **Köszönet és zárás.**
>
> ## Jegyzetelés
>
> Ha lehet, a tesztet ketten vezessétek: egy moderátor és egy jegyzetelő. Így a moderátor a résztvevőre figyelhet. Egyszerű jegyzettáblázat:
>
> | Feladat | Megfigyelés | Szó szerinti idézet | Következmény | Feltételezett ok | Nyitott kérdés |
> |----|----|----|----|----|----|
> | Visszaküldés indítása | Háromszor visszatért a kezdőlapra, majd a láblécben a „Szállítás” oldalt nyitotta meg | „Hol tudom megnézni, mit rendeltem?” | Két perc után sem találta a visszaküldést | A visszaküldés csak a rendelés részleteinél érhető el | Várná-e a fiók menüjében? |
>
> Az „a navigáció rossz” nem megfigyelés. A „résztvevő háromszor visszatért a kezdőlapra, miközben a visszaküldést kereste” igen. A későbbi értelmezés lehet: „a visszaküldés nem ott van, ahol várják”, de ezt jelöld hipotézisként. Ugyanazt a három fajtát különítjük el, mint a 2. fejezetben: idézet, megfigyelés, értelmezés.
>
> ## Mit mérjünk?
>
> A mérőszám a kérdéshez tartozzon. Korai használhatósági tesztben gyakran ezek közül érdemes választani:
>
> | Mérőszám | Mit jelent? | Mikor hasznos? |
> |----|----|----|
> | **Feladatsiker** | A résztvevő elérte-e a célt (igen / részben / nem) | Mindig |
> | **Segítségkérés** | Hányszor kért segítséget | Az érthetőség vizsgálatához |
> | **Hibák száma és súlya** | Hány hibát vétett, volt-e kritikus hiba | A hibamegelőzés vizsgálatához |
> | **Feladatidő** | Mennyi idő alatt végezte el | Ha a gyorsaság valódi érték, és a feladatok összehasonlíthatók |
> | **Megfigyelhető bizonytalanság** | Megállt, visszalépett, kételkedett | Kvalitatív jelzés |
> | **Megértés** | Saját szavaival helyesen el tudja-e mondani a következményt | Tartalmi és bizalmi kérdéseknél |
> | **Elégedettség (SUS)** | Szubjektív értékelés kérdőívvel | Változatok vagy körök összehasonlításához |
>
> A **kritikus hiba** olyan hiba, amely megakadályozza vagy súlyosan félreviszi a fő feladatot. Időt mérni csak akkor értelmes, ha a feladatok és a résztvevők összehasonlíthatók, és a gyorsaság valóban érték; egy orvosi vagy pénzügyi döntésnél a túl gyors választás akár kockázat is lehet. Hangos gondolkodás közben ráadásul mindenki lassabb, ezért ilyenkor az idő csak tájékoztató jellegű.
>
> A **SUS** (System Usability Scale, rendszerhasználhatósági skála) John Brooke tízállításos kérdőíve, amelyre a résztvevő ötfokú skálán válaszol; a válaszokból 0–100 közötti pontszám számítható. Hasznos, gyors összehasonlító szám, de kis mintán (három–öt fő) nem általánosítható, és nem mondja meg, mi a baj, csak azt, hogy valami nincs rendben.
>
> Minőségi jelzés az is, ha a résztvevő a folyamat végén saját szavaival helyesen el tudja mondani a következményt: tudja-e, meddig küldheti vissza a terméket, ki fizeti a postát, és mikor kapja vissza a pénzt. Ez a megértést méri, nem a kattintások számát.
>
> ## Példa: a visszaküldési teszt feladatai
>
> Az előző leckében megtervezett visszaküldési teszthez a csapat három feladatot ír:
>
> 1.  **Tájékozódó:** „Két hete vettél egy pulóvert ebben a boltban. Nézz utána, meddig küldheted még vissza, ha mégsem tetszik.” Siker: meg tudja mondani a határidőt.
> 2.  **Fő feladat:** „Kiderült, hogy a pulóver kicsi. Intézd el, hogy visszakapd az árát.” Siker: elindítja a visszaküldést, és el tudja mondani, mi a következő lépése (csomag feladása, határidő).
> 3.  **Megértés:** „Mennyibe kerül neked a visszaküldés, és mikor kapod vissza a pénzt?” Siker: helyesen nevezi meg a postaköltség szabályát és a visszatérítés idejét.
>
> Az egyik résztvevő a második feladatnál a „Fiókom” menüben keresi a visszaküldést, nem találja, és megkérdezi: „Ez nincs is benne?” A moderátor nem mutat rá, hol van, hanem visszakérdez: „Hol számítanál rá?” A válasz: „A rendeléseim között, a pulóver mellett. Vagy a Fiókomban, hogy »Visszaküldés«.” A lelet nem az, hogy „nem találta a gombot”, hanem hogy a visszaküldés belépési pontja nem ott van, ahol a résztvevők keresik.
>
> ## Gyakori tévhitek
>
> | Állítás | Pontosítás |
> |----|----|
> | „A user story-ból közvetlenül tesztfeladat lesz.” | A story iránya a tervezés; a tesztfeladat konkrét helyzetbe ágyazott kérés, amely nem árulja el a megoldást. |
> | „A mérőszám mindig szám.” | Egy előre meghatározott megfigyelés vagy a helyes megértés is értékes mérőjel. |
> | „A tesztfeladatnak meg kell neveznie a funkciót.” | Ez elrejti, hogy a felhasználó egyáltalán megtalálná vagy felismerné-e a funkciót. |
> | „A moderátor feladata, hogy segítsen a résztvevőnek.” | A segítség eltünteti az adatot; a moderátor a biztonságos helyzetet teremti meg. |
>
> ## Röviden
>
> - A tesztfeladat célt ad, nem vezérlőt; a sikerfeltétel előre rögzített.
> - A moderátor hallgat, semlegesen és visszatükrözve kérdez, és nem ment meg az elakadásból; a jegyzetben külön van a megfigyelés, az idézet és az értelmezés.
> - A mérőszámot a kérdéshez választjuk; kis mintán a kvalitatív jelzés és a megértés fontosabb a számnál.
>
> ## Ellenőrző kérdések
>
> 1.  A tesztfeladatod a célt vagy a vezérlőt nevezi meg? Írd át, ha szükséges.
> 2.  Mit mondanál, ha a résztvevő azt kérdezi: „Ide kell kattintani?”
> 3.  Mikor szakítanál meg egy elakadást, és hogyan?
> 4.  Melyik mérőszám mutatná meg legjobban, hogy a felhasználó érti a következményt, és miért nem a feladatidő?
>
> 
>
> Jegyzetek
>
> 
>
> **Források és továbbolvasás**
>
> - John Brooke: *SUS: A „quick and dirty” usability scale* (1996) – a SUS kérdőív eredeti leírása, angolul. A pontszám számítási szabályait használat előtt az eredeti leírásból ellenőrizd.
> - [Talking with Participants During a Usability Test (Nielsen Norman Group)](https://www.nngroup.com/articles/talking-to-users/) – a moderátori visszakérdezés technikái, angolul.
>
> **Egyszerűsítések és korlátok**
>
> - A visszaküldési példa kitalált.
>
> 
>
>

### Leletek, súlyosság és priorizálás

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/08/08-03-findings-severity-and-prioritization/

##### Célok

A lecke végére a tesztjegyzetekből bizonyítékokra épülő leletet tudsz írni, meg tudod becsülni egy probléma súlyosságát, és a javításokat nem személyes ízlés, hanem felhasználói hatás, gyakoriság, helyreállíthatóság és ráfordítás alapján rendezed sorba.

##### Miért nem elég a jegyzet?

A teszt végén tele van a jegyzetfüzeted megfigyelésekkel, idézetekkel és benyomásokkal. A következő lépés nem az, hogy egyenként kijavítod őket, hanem hogy rendszerezed: mi a valódi probléma, mennyire súlyos, és mit érdemes először javítani. A lelet az az eszköz, amellyel a nyers megfigyelésből megvitatható, javítható tétel lesz.

Ez azért is fontos, mert a javításról többnyire nem egyedül döntesz. A leleteket meg kell mutatni a csapatnak, a fejlesztőknek és a megrendelőnek, akik nem voltak ott a teszten. Számukra a lelet a bizonyíték: ha jól van megírva, a probléma vita nélkül érthető; ha csak egy vélemény („a visszaküldés nem intuitív”), könnyű lesöpörni.

##### A lelet szerkezete

> **Megjegyzés**
>
> Kulcsgondolat

> **Megjegyzés**
>
> A lelet nem címke, mint a „rossz UX” vagy a „nem intuitív menü”. A lelet leírja a megfigyelést, az érintett feladatot, a következményt és a feltételezett okot. Például: „Öt résztvevőből három nem találta a visszaküldés indítását, mert a fiók menüjében és a súgóban kereste; a visszaküldés csak a rendelés részletes oldaláról indítható. Kettő feladta, és azt mondta, inkább írna az ügyfélszolgálatnak.” Ez már megvitatható és javítható.
>
> A **használhatósági lelet** (finding) bizonyítékokkal alátámasztott, egy feladatra és annak következményére vonatkozó használhatósági probléma.
>
> ### Lelet-sablon
>
> | Mező                 | Tartalom                                      |
> |----------------------|-----------------------------------------------|
> | **Cím**              | Rövid, tárgyszerű megfogalmazás (nem „rossz”) |
> | **Feladat**          | Melyik feladatban jelentkezett                |
> | **Megfigyelés**      | Mit láttunk, hány résztvevőnél                |
> | **Bizonyíték**       | Egy-két szó szerinti idézet, képernyőkép      |
> | **Következmény**     | Mit okozott a feladatnak, a felhasználónak    |
> | **Feltételezett ok** | Hipotézis, nem tény                           |
> | **Súlyosság**        | Lásd lent                                     |
> | **Javítási irány**   | Hipotézis, nem kész megoldás                  |
>
> Kapcsold össze az azonos jelenségeket, de ne olvaszd össze erőszakkal a különböző okokat. Két résztvevő ugyanott akadhat el más-más elvárással; ez az eltérés is fontos eredmény lehet. A pozitív megfigyeléseket is érdemes leírni („mindenki elsőre megértette a visszatérítés idejét”), mert ezeket a következő változatban nem szabad elrontani.
>
> ## Súlyosság
>
> A **súlyosság** a probléma felhasználói hatásának, gyakoriságának és helyreállíthatóságának együttes becslése. Három tényező alakítja:
>
> 1.  **Hatás:** mennyire érinti a fő feladatot? Megakadályozza, lassítja, vagy csak zavar?
> 2.  **Gyakoriság:** hányan és milyen gyakran futnak bele a valós használatban?
> 3.  **Helyreállíthatóság:** vissza tudja-e hozni a helyzetet a felhasználó, vagy tartós a következmény?
>
> Nielsen eredeti skálája ötfokú (0-tól 4-ig, ahol a 0 azt jelenti, hogy nem használhatósági probléma). A gyakorlatban jól használható ennek négyfokú változata:
>
> | Szint | Név | Jelentés | Példa |
> |----|----|----|----|
> | 4 | **Kritikus** | Megakadályozza a feladatot, vagy hibás döntéshez, kárhoz vezet | A vásárló azt hiszi, elindította a visszaküldést, pedig nem |
> | 3 | **Súlyos** | Jelentősen lassít, vagy külső segítséget igényel | Nem találja a visszaküldést, az ügyfélszolgálathoz fordul |
> | 2 | **Közepes** | Bosszantó, de megkerülhető | A visszaküldési ok legördülő listája túl hosszú |
> | 1 | **Kozmetikai** | Esztétikai vagy könnyen megkerülhető | Eltérő ikonstílus a rendelési oldalon |
>
> Ne téveszd össze a látványos és a súlyos problémát. Egy feltűnően elcsúszott ikon minden résztvevőnek szemet szúr, de nem akadályoz semmit; egy apró, félreérthető mondat a visszatérítés feltételeiről viszont pénzvesztést okozhat. A súlyosság becslését érdemes ketten-hárman, egymástól függetlenül elvégezni, majd egyeztetni, mert egy ember könnyen a legemlékezetesebb jelenetet ítéli a legsúlyosabbnak.
>
> ## Prioritás és javítás
>
> A **prioritás** a javítások indokolt sorrendje. A súlyosság és a prioritás nem azonos: a prioritás a súlyosságot a megvalósítás ráfordításával és a bizonytalansággal együtt mérlegeli.
>
> Mérlegelendő:
>
> - a várható felhasználói hatás;
> - a megvalósítás ráfordítása (ezt a fejlesztővel együtt érdemes becsülni);
> - a bizonytalanság: biztosak vagyunk-e az okban?
> - a más területekre gyakorolt következmény.
>
> Minden lelethez írj **javítási hipotézist**, ne azonnal végleges megoldást. A „tegyük láthatóvá a visszaküldés indítását ott, ahol a résztvevők keresték” jobb, mint a „tegyünk egy piros gombot a fejlécbe”. A hipotézis szerkezetét a 9. fejezetben részletezzük. A gyors javítás nem mindig a legfontosabb; a nagy hatású, de bizonytalan okú problémánál előbb érdemes két-három változatot kipróbálni.
>
> ```
> flowchart TD
>     A["Megfigyelt viselkedés"] --> B["Lelet<br>bizonyítékkal"]
>     B --> C["Felhasználói<br>következmény"]
>     C --> D["Súlyosság<br>(1–4)"]
>     D --> E["Javítási hipotézis"]
>     E --> F["Prioritás<br>(hatás, ráfordítás, bizonytalanság)"]
> ```
>
> ## Példa: a visszaküldési teszt leletei
>
> Az öt résztvevős visszaküldési teszt után a csapat négy leletet ír. A három legfontosabb:
>
> **1. A visszaküldés indítása nem található.** Feladat: visszaküldés indítása. Megfigyelés: öt résztvevőből három a fiók menüjében és a súgóban kereste; kettő feladta, és azt mondta, inkább e-mailt írna. Idézet: „Ez nincs is benne?” Következmény: a vásárló nem tudja önállóan elindítani a visszaküldést, az ügyfélszolgálat terhelése nő. Feltételezett ok: a visszaküldés csak a rendelés részletes oldaláról indítható. **Súlyosság: 3** (gyakori, súlyosan lassít, de ügyfélszolgálattal helyreállítható). Javítási irány: a visszaküldés indítása a fiók menüjéből és a rendeléslistából is elérhető legyen.
>
> **2. A visszaküldés elküldése nem egyértelmű.** Megfigyelés: két résztvevő az összefoglaló oldalon („Visszaküldés áttekintése”) azt hitte, már kész, és bezárta az oldalt; a visszaküldés így nem jött létre. Következmény: a vásárlónak csak a határidő lejárta után derül ki, hogy nem küldött vissza semmit, és elveszíti a pénzét. **Súlyosság: 4** (ritkább, de nem helyreállítható kárt okoz). Javítási irány: az összefoglaló oldal címe és gombja egyértelművé teszi, hogy még egy lépés hátravan („Visszaküldés elküldése”), a sikeres beküldés után pedig visszaigazolás és e-mail érkezik.
>
> **3. A postaköltség szabálya félreérthető.** Megfigyelés: öt résztvevőből négyen azt mondták, a visszaküldés ingyenes; valójában csak a hibás termék visszaküldése ingyenes. Következmény: meglepetés a visszatérített összegnél, panasz. **Súlyosság: 3.** Javítási irány: a szabály a visszaküldés okának kiválasztása után, a konkrét esetre szabva jelenjen meg („Méretcserénél a postaköltség 4,90 €, ezt levonjuk a visszatérítésből”).
>
> **Prioritás:** a 2. lelet az első, mert kritikus, és a javítása kis ráfordítás (szöveg és egy visszaigazoló képernyő). A 3. lelet a második (szinte csak szövegmódosítás). Az 1. lelet nagy hatású, de a navigáció átszervezése nagyobb munka, és nem biztos, hol várják a legtöbben a belépési pontot; ezt a csapat két változattal újra teszteli.
>
> ## Gyakori tévhitek
>
> | Állítás | Pontosítás |
> |----|----|
> | „Minden lelet egyformán fontos.” | A súlyosság és a prioritás segít a sorrendben; a kozmetikai hiba nem előzheti meg a kritikusat. |
> | „A lelet maga a megoldás.” | A lelet a probléma leírása; a megoldás hipotézis, amelyet ellenőrizni kell. |
> | „Ha csak egy résztvevő akadt el, nem számít.” | Egy súlyos, nem helyreállítható akadály egyetlen résztvevőnél is jelentős lehet; a megfogalmazásban jelezd a mintát. |
>
> ## Röviden
>
> - A lelet megfigyelést, bizonyítékot, feladatot, következményt és feltételezett okot tartalmaz, nem véleményt.
> - A súlyosság a hatás, a gyakoriság és a helyreállíthatóság együttese; a látványos probléma nem feltétlenül súlyos.
> - A prioritás a súlyosságot a ráfordítással és a bizonytalansággal mérlegeli; a javítási irány hipotézis, nem kész megoldás.
>
> ## Ellenőrző kérdések
>
> 1.  Megfigyelést vagy véleményt tartalmaz a leleted? Írd át, ha véleményt.
> 2.  Miért kapott a példában a ritkább „nem egyértelmű elküldés” magasabb súlyosságot, mint a gyakoribb „nem található indítás”?
> 3.  Melyik javítási javaslatod igényel új tesztet, és miért?
> 4.  Hogyan fogalmaznád meg a problémát megoldási javaslat nélkül?
>
> 
>
> Jegyzetek
>
> 
>
> **Források**
>
> - Jakob Nielsen: [Severity Ratings for Usability Problems (Nielsen Norman Group)](https://www.nngroup.com/articles/how-to-rate-the-severity-of-usability-problems/) – az eredeti 0–4 skála és a súlyosság tényezői, angolul.
>
> **Egyszerűsítések és korlátok**
>
> - A visszaküldési teszt és a leletek kitaláltak. A négyfokú skála a tananyag egyszerűsítése.
>
> 
>
>

### Figma – Változók, stílusok és mini UI-irányelv

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/08/08-04-figma-styles-and-ui-guideline/

##### Cél

A tesztek alapján finomított felületeket következetes vizuális nyelvvel látod el. A 6.3 leckében tanult döntéseket (szín, tipográfia, térköz) a Figmában újrahasználható **változókként** és **szövegstílusokként** rögzíted, világos és sötét móddal, és rövid UI-irányelvet írsz hozzájuk. A gyakorlat végére elkészül a 8. házi feladat UI-irányelve.

##### Miért kell UI-irányelv?

Ha minden képernyőn „érzésre” választasz színt és betűméretet, a felület minden nézetben kicsit eltérő lesz, és a felhasználó nem tudja a korábbi tapasztalatát használni. Az **UI-irányelv** (UI guideline) azt rögzíti, milyen vizuális döntések érvényesek az egész termékre, és mikor melyiket használjuk. Nem díszítés, hanem a hierarchia és a következetesség eszköze.

##### Változók és stílusok a Figmában

A Figmában két eszközzel rögzítheted a vizuális döntéseket:

- **Változó** (variable): egy elnevezett érték (szín, szám, szöveg vagy logikai érték), amelyet elemek tulajdonságaihoz köthetsz. Ha a változó értéke módosul, minden hozzá kötött elem követi. A változók **gyűjteményekbe** (collections) rendezhetők, és egy gyűjteménynek több **módja** (modes) lehet: például a „Felület/háttér” változó világos módban fehér, sötét módban sötétszürke.
- **Stílus** (style): több tulajdonság együttese egy néven. A **szövegstílus** (text style) például betűtípust, méretet, vastagságot és sorközt foglal magában.

A gyakorlatban a színeket és a térközöket változókkal, a szövegformázást szövegstílusokkal érdemes rögzíteni.

Hasznos a változókat **két szintre** osztani:

1.  **Alapértékek** (primitívek): a paletta konkrét színei, szerep nélkül, például `kék/600`, `szürke/100`.
2.  **Szemantikus változók:** a szerepek, amelyek egy alapértékre *hivatkoznak* (ezt a Figma álnévnek, aliasnak nevezi), például `szöveg/elsődleges` → `szürke/900`, `művelet/elsődleges` → `kék/600`.

A képernyőkön mindig a szemantikus változókat használd. Ha a sötét módban a `szöveg/elsődleges` egy másik alapértékre mutat, a képernyő egyetlen mód-váltással átvált, és egyetlen elemet sem kell kézzel átszínezni. Ugyanez a kétszintű szerkezet jelenik meg a kódban is, a design tokeneknél (9.4).

##### A mini UI-irányelv tartalma

**Színek, szerepek szerint:**

| Szemantikus változó | Szerep | Szabály |
|----|----|----|
| `művelet/elsődleges` | A fő gomb és a kiemelés | Képernyőnként egy elsődleges gomb |
| `szöveg/elsődleges`, `szöveg/másodlagos` | Szöveg | Kontraszt a háttéren legalább 4,5 : 1 |
| `felület/háttér`, `felület/kártya`, `felület/keret` | Hátterek, keretek | A keretek kontrasztja legalább 3 : 1, ha információt hordoznak |
| `állapot/siker`, `állapot/figyelmeztetés`, `állapot/hiba` | Visszajelzés | Mindig szöveggel vagy ikonnal együtt |

**Tipográfia:** legalább főcím, alcím, törzsszöveg, címke és gombfelirat szövegstílus, a 6.3 leckében tanult skála szerint (például 28 / 20 / 16 / 14 / 16 félkövér), 1,4–1,6-os sorközzel a törzsszövegnél.

**Térközök:** az alapegység (például 8) és a skála (4, 8, 16, 24, 32) számváltozóként.

**Elemszabályok:**

- **Gomb:** képernyőnként egy elsődleges; a felirat a következményt nevezi meg; állapotai alap, fókusz, lenyomott, tiltott, betöltő; az érintési méret legalább 24 × 24 CSS pixel, kényelmesen nagyobb.
- **Beviteli mező:** a címke a mező fölött van (nem csak helykitöltő szöveg); állapotai alap, fókusz, kitöltött, hibás (szöveges hibaüzenettel), tiltott.
- **Ikon:** egyetlen ikonkészlet, következetes vonalvastagsággal; fontos vagy félreérthető műveletnél szöveges címkével; minden ikonnak legyen szöveges alternatívája.

##### Feladat: a mini UI-irányelv a Figmában

1.  **Hozz létre egy „UI-irányelv” oldalt** a Figma-fájlban.
2.  **Nyisd meg a változók panelt:** kijelölés nélkül a jobb oldali panelen a helyi változók (Local variables) megnyitásával.
3.  **Hozz létre egy „Paletta” gyűjteményt** az alapértékekkel: egy elsődleges szín 3–5 árnyalata, egy 5–7 lépcsős semleges skála, és a szemantikus színek (siker, figyelmeztetés, hiba).
4.  **Hozz létre egy „Téma” gyűjteményt** a szemantikus változókkal (lásd a táblázatot), és mindegyiket állítsd álnévvel egy palettaértékre.
5.  **Adj a „Téma” gyűjteményhez egy második módot** („Sötét”; ehhez oktatási vagy fizetős Figma-csomag kell, lásd a jegyzetet), és állítsd be benne a szemantikus változók sötét módbeli értékét.
6.  **Mérd a kontrasztot:** a szöveg–háttér párosításokat mindkét módban ellenőrizd egy kontrasztellenőrző bővítménnyel, és írd fel az arányokat az irányelv oldalára.
7.  **Hozz létre számváltozókat a térközökhöz** (`térköz/1` = 8, `térköz/2` = 16 …), és kösd őket az Auto Layout-keretek térközéhez és belső margójához.
8.  **Hozd létre a szövegstílusokat** (Text styles): főcím, alcím, törzsszöveg, címke, gombfelirat.
9.  **Alkalmazd a változókat és stílusokat** a finomított képernyőkön: a meglévő színeket és szövegeket cseréld a változókra és stílusokra.
10. **Próbáld ki a módváltást:** egy képernyő keretén állítsd a „Téma” gyűjteményt „Sötét” módra, és ellenőrizd, hogy minden elem átvált-e. Ami nem vált át, az még nem változóhoz kötött szín.
11. **Írd meg a szabályokat:** a gomb, a mező és az ikon szabályait 2–3 mondatban, és oszd meg a fájlt.

##### Ellenőrzőlista

- A színek szerepek szerint vannak elnevezve, és a képernyőkön a szemantikus változók szerepelnek, nem az alapértékek.
- A sötét mód működik, és a kontrasztok mindkét módban ellenőrizve vannak.
- A szövegek stílusokkal vannak formázva, nem egyedi beállításokkal.
- A gomb és a mező állapotai dokumentáltak; a hibajelzés nem csak színen alapul.
- Az irányelv rövid, de használható: valaki más is képes lenne követni.

##### Tanulási források

- [Figma Learn – hivatalos súgó](https://help.figma.com/): keress rá a „variables”, „modes”, „text styles” kifejezésekre
- [W3C – WCAG 2.2 gyorsreferencia](https://www.w3.org/WAI/WCAG22/quickref/) (angol)

> **Megjegyzés**
>
> Jegyzetek

**Források és továbbolvasás**

- A Figma felülete és a menüpontok neve változhat; ha egy lépés nem pontosan így látszik, keress rá a Figma Learn oldalán.
- A Figma súgója szerint a változók módjait az oktatási (Education) és a fizetős csomagokban lehet használni; az ingyenes Starter csomag ezt nem feltétlenül tartalmazza. Hallgatóként igényelheted az oktatási csomagot. Ha a módok nem érhetők el, az 5. és a 10. lépést hagyd ki, és a sötét módot elég szövegesen leírnod az irányelvben.

### Házi feladat – Használhatósági teszt, leletek és mini UI-irányelv

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/08/08-00-homework/

Tesztelj a prototípust legalább három releváns résztvevővel, értékeld az eredményeket, és finomítsd a felületet a leletek alapján. A finomított képernyőkhöz állíts össze mini UI-irányelvet, hogy a vizuális döntések következetesek és indokoltak legyenek.

##### Leadandó

- megosztható Figma-link a frissített prototípussal;
- tesztterv: tanulási cél (1–2), résztvevő-leírás, feladatok forgatókönyvvel, sikerkritérium és rögzítendő mérőszámok;
- hozzájáruló nyilatkozat vagy a szóbeli tájékoztatás szövege;
- legalább három rövid használhatósági teszt anonimizált megfigyelési jegyzetei (feladat, megfigyelés, idézet, értelmezés);
- leletek súlyossági sorrendben, a leckében tanult szerkezetben;
- a kiválasztott javítások indoklása, külön kitérve arra, hogyan segítik a fő feladat érthetőségét vagy hozzáférhetőségét;
- mini UI-irányelv a Figmában: szerepek szerint elnevezett színváltozók (kontrasztellenőrzéssel, ha elérhető, sötét móddal is), szövegstílusok, térközök, valamint a releváns gomb-, input- és ikonhasználati szabályok.

##### Értékelési szempontok

- A teszt célja és feladatai a prototípus kérdéséhez igazodnak, a feladat nem árulja el a megoldást.
- A jegyzetben elkülönül a megfigyelés, az idézet és az értelmezés.
- A lelet bizonyítékot, érintett feladatot és következményt tartalmaz.
- A vizuális döntések indokoltak (megfigyelés vagy hozzáférhetőségi elv), nem ízlés alapján születtek.
- A kontrasztértékek megfelelnek az AA szintnek, vagy az eltérés indokolt.

##### Megjegyzés a terjedelemről

A feladat sok elemet tartalmaz, ezért érdemes időben elkezdeni a toborzást és a tesztelést. A mini UI-irányelv lehet rövid: néhány szín, két–három szövegstílus, egy gomb- és egy beviteli mező-szabály elég, ha következetes és indokolt.

---

## 9. fejezet — Iteráció és validáció

### Iteráció és validáció

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/09/09-00-overview/

A teszt eredménye nem hibajegyzék: bizonyíték, amely alapján hipotéziseket, kompromisszumokat és javításokat kezelünk. A fejezet a hipotézisek és a döntési napló, a javítási ciklusok és kompromisszumok, az eredmények és a következő lépések kapcsolatát, végül azt, hogyan kerül a terv a fejlesztőcsapathoz. A gyakorlati lecke az ismétlődő felületi elemeket komponensekké, variánsokká és mini design systemmé rendezi Figmában.

- [Hipotézisek és döntési napló](https://pte-mik.github.io/info/ux-ui-hu/content/09/09-01-hypotheses-and-decision-log/)
- [Javítási ciklus és kompromisszumok](https://pte-mik.github.io/info/ux-ui-hu/content/09/09-02-improvement-cycles-and-tradeoffs/)
- [Eredmények és következő lépés](https://pte-mik.github.io/info/ux-ui-hu/content/09/09-03-results-and-next-steps/)
- [Átadás a fejlesztésnek](https://pte-mik.github.io/info/ux-ui-hu/content/09/09-04-design-handoff/)
- [Figma – Komponensek, variánsok és mini design system](https://pte-mik.github.io/info/ux-ui-hu/content/09/09-05-figma-components-and-design-system/)

### Hipotézisek és döntési napló

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/09/09-01-hypotheses-and-decision-log/

##### Célok

A lecke végére a kutatási vagy tesztleletből ellenőrizhető tervezési hipotézist tudsz megfogalmazni. Tudod, miért nem emlékezetből kell a döntéseket magyarázni, és döntési naplóban tudod rögzíteni a bizonyítékot, a változtatást, a várt hatást és a megmaradó bizonytalanságot.

##### Miért nem elég „kijavítani” a hibát?

A teszt után a legkézenfekvőbb reakció az, hogy a leleteket sorban kijavítod. Ez gyakran működik, de van egy kockázata: a tünetet javítod, nem az okot. Ha a résztvevők nem veszik észre a visszaküldés határidejét, a nagyobb betű talán segít; de ha az ok az, hogy a határidő rossz helyen jelenik meg, a következő teszten ugyanott akadnak el, csak nagyobb betűvel.

A hipotézis rákényszerít, hogy kimondd az ok-okozati feltevésedet, és így ellenőrizhetővé tedd. Ha a javítás nem működik, a hipotézisből azt is látod, *melyik feltevésed* volt hibás, és nem kell elölről kezdened.

##### A leletből hipotézis

> **Megjegyzés**
>
> Kulcsgondolat

> **Megjegyzés**
>
> Egy tesztlelet nem mondja meg automatikusan, mit kell megépíteni. Ha a résztvevők nem veszik észre a postaköltség szabályát, több oka is lehet: túl későn jelenik meg, rossz a megfogalmazása, túl hosszú a szöveg, vagy a felhasználó nem ezen a ponton várja. A javítás előtt fogalmazd meg, mit gondolsz az okról, és milyen hatást vársz a változtatástól.
>
> A **tervezési hipotézis** ellenőrizhető feltevés egy változtatás várható hatásáról. Az 1. fejezetben a *feltételezés* még nem ellenőrzött állítás volt a helyzetről; a hipotézis ennél pontosabb, mert egy változtatást és egy hatást köt össze. Hasznos forma:
>
> > **Ha \[változtatás\], akkor \[felhasználói viselkedés vagy megértés\] javul, mert \[feltételezett ok\].**
>
> Például: „Ha a postaköltség szabályát a visszaküldés okának kiválasztása után, az adott esetre szabva jelenítjük meg, akkor a résztvevők az elküldés előtt helyesen meg tudják mondani, mennyibe kerül nekik a visszaküldés, mert a szabály a döntés pillanatában és a saját helyzetükre vonatkoztatva lesz látható.” Ez nem garantálja a sikert, de tesztelhető állítást ad.
>
> ### Mitől jó egy hipotézis?
>
> - **Ellenőrizhető:** a hatás megfigyelhető (megfigyelés, mérőszám), nem hangulat.
> - **Egyetlen változtatásra vonatkozik,** különben nem tudod, melyik hatott.
> - **Tartalmaz okot** („mert…”), amelyből tanulhatsz, ha téves.
> - **Sikerkritérium tartozik hozzá:** mi alapján mondod majd, hogy bevált?
>
> Hasonlítsd össze:
>
> | Gyenge | Miért gyenge? | Jobb |
> |----|----|----|
> | „Az új visszaküldési oldal jobb lesz.” | Nem mondja meg, mi változik, és miből látszik | „Ha a visszaküldés indítása a rendeléslistából is elérhető, akkor a résztvevők külső segítség nélkül megtalálják, mert ott keresték.” |
> | „Áttervezzük a pénztárt, és tisztázzuk a díjakat.” | Több változtatás egyszerre, ok nélkül | Két külön hipotézis, mindegyik egy változtatással |
>
> ## Mire való a döntési napló?
>
> Az **iteráció** a terv módosítása új bizonyíték alapján. A **döntési napló** a tervezési döntések indokát és következményét rögzítő dokumentum. Projekt közben gyorsan elfelejtődik, miért került át egy elem, miért hagytunk el egy funkciót, és milyen bizonyíték alapján választottunk két megoldás között. A döntési napló ezt nem adminisztrációként, hanem tanulási eszközként kezeli.
>
> A szoftverfejlesztésben ugyanez a gondolat jelenik meg az architektúra-döntési jegyzőkönyvekben (Architecture Decision Record, ADR): a fejlesztőcsapatok is leírják, mit döntöttek, milyen helyzetben, milyen alternatívák közül és milyen következményekkel. Ha közös csapatban dolgozol fejlesztőkkel, érdemes ugyanazt a formát használni.
>
> Egy bejegyzés mezői:
>
> | Mező                       | Tartalom                       |
> |----------------------------|--------------------------------|
> | **Dátum, iteráció**        | Mikor és melyik körben         |
> | **Kiinduló bizonyíték**    | Melyik lelet, hány résztvevő   |
> | **Hipotézis**              | Ha… akkor… mert…               |
> | **Választott változtatás** | Mit módosítottál               |
> | **Elvetett alternatíva**   | Mit nem csináltál, és miért    |
> | **Várt hatás**             | Mi javul, és hogyan ellenőrzöd |
> | **Nyitott kérdés**         | Mi marad bizonytalan           |
>
> A napló a későbbi prezentációban is segít (10. fejezet). Nem azt kell mondanod, hogy „így jobbnak tűnt”, hanem meg tudod mutatni, melyik résztvevői viselkedésből indultál ki, mit változtattál, és milyen korlát maradt. Ha az új változat mégsem működik, a napló akkor is érték: nem futsz bele újra ugyanabba a zsákutcába.
>
> ## Bizonyíték és bizonytalanság
>
> Ne adj nagyobb bizonyosságot az eredménynek, mint amennyit a kutatás megenged. Három résztvevő ismétlődő elakadása erős jel a prototípus javítására, de nem bizonyítja, hogy minden felhasználó ugyanígy viselkedik élesben. A naplóban jelöld, hogy egy döntés **kutatási adat, szakmai alapelv, korlát vagy feltételezés** alapján született-e (az 1. fejezet bizonyítékcímkéi szerint).
>
> ## Példa: a visszaküldés naplóbejegyzése
>
> A 8. fejezet visszaküldési tesztjének legsúlyosabb lelete az volt, hogy két résztvevő az összefoglaló oldalon („Visszaküldés áttekintése”) azt hitte, már elküldte a kérését, és bezárta az oldalt. A csapat ebből hipotézist ír, és rögzíti a naplóban:
>
> | Mező | Bejegyzés |
> |----|----|
> | Iteráció | 2\. kör |
> | Bizonyíték | Öt résztvevőből kettő az összefoglalót véglegesítésnek hitte, és bezárta az oldalt (kutatási adat) |
> | Hipotézis | Ha az összefoglaló oldal tetején állapotsor jelzi, hogy „Még nem küldted el”, és a gomb felirata „Visszaküldés elküldése” lesz, akkor a résztvevők megkülönböztetik az áttekintést az elküldéstől, mert a két lépés közötti különbség láthatóvá válik |
> | Változtatás | Állapotsor az oldal tetején, a gomb feliratának módosítása, sikeres elküldés után külön visszaigazoló képernyő és e-mail |
> | Elvetett alternatíva | Az összefoglaló oldal elhagyása (a résztvevők a tesztben szívesen ellenőrizték a visszaküldött tételeket); felugró megerősítő ablak (riasztási vakság, 7.1) |
> | Várt hatás | A 3. kör tesztjén minden résztvevő helyesen mondja meg, hogy a visszaküldés elküldésre került-e |
> | Nyitott kérdés | Mobilon, kis képernyőn elég hangsúlyos marad-e az állapotsor? |
>
> Figyeld meg, hogy a bejegyzés nemcsak a döntést rögzíti, hanem az elvetett alternatívákat is, indoklással. Ha valaki a csapatból két hét múlva azt javasolja, hogy „tegyünk be egy megerősítő ablakot”, a naplóból látszik, hogy ezt már mérlegelték, és miért nem ez lett.
>
> ## Gyakori tévhitek
>
> | Állítás | Pontosítás |
> |----|----|
> | „A döntési napló csak a végén kell.” | A döntéshez közeli rögzítés pontosabb, és a következő iterációt is segíti. |
> | „A hipotézis azt jelenti, hogy már tudjuk a megoldást.” | Éppen ellenkezőleg: kimondja, mit kell még ellenőrizni. |
> | „Egyszerre többet is javíthatok.” | Több egyidejű változtatásnál nem derül ki, melyik hatott; a kisebb lépések tanulságosabbak. |
>
> ## Röviden
>
> - A lelet nem mondja meg automatikusan a megoldást; előbb az okot és a várt hatást kell kimondani.
> - A hipotézis formája: ha \[változtatás\], akkor \[viselkedés\] javul, mert \[ok\]; ellenőrizhető, és egyetlen változtatásra szól.
> - A döntési napló a bizonyítékot, a változtatást, az elvetett alternatívát, a várt hatást és a nyitott kérdést rögzíti, a bizonyosságot pedig a minta korlátaihoz igazítja.
>
> ## Ellenőrző kérdések
>
> 1.  Melyik leletedből tudsz ma hipotézist írni, és mi benne az ok?
> 2.  Miért kell a hipotézisnek egyetlen változtatásra vonatkoznia?
> 3.  Miért érdemes az elvetett alternatívákat is rögzíteni?
> 4.  Melyik változtatásod mögött maradt a legtöbb bizonytalanság?
>
> 
>
> Jegyzetek
>
> 
>
> **Források és továbbolvasás**
>
> - Az architektúra-döntési jegyzőkönyv (ADR) eredeti leírása: Michael Nygard: [Documenting Architecture Decisions](https://cognitect.com/blog/2011/11/15/documenting-architecture-decisions) (2011), angolul.
>
> **Egyszerűsítések és korlátok**
>
> - A visszaküldési példa a 8. fejezet kitalált tesztjének folytatása.
>
> 
>
>

### Javítási ciklus és kompromisszumok

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/09/09-02-improvement-cycles-and-tradeoffs/

##### Célok

A lecke végére érted, hogy az iteráció nem a résztvevők minden javaslatának beépítése. Alternatívákat tudsz összehasonlítani, a kompromisszumokat láthatóvá tudod tenni, a változtatásokat újabb bizonyítékkal ellenőrzöd, és előre ki tudod mondani, mikor állsz meg.

##### Miért ciklus, és nem egyszeri javítás?

A tervezés ritkán lineáris: kutatás, terv, teszt, kész. A valóságban a teszt új kérdéseket nyit, a javítás új mellékhatásokat okozhat, és az új változat új tesztet kíván. A ciklikus szemlélet ezt elfogadja, és úgy szervezi a munkát, hogy minden kör a bizonytalanság egy részét csökkentse.

Ez a gondolat a szoftverfejlesztésből is ismerős: az agilis módszerek rövid, ismétlődő ciklusokban dolgoznak, és minden ciklus végén visszajelzést gyűjtenek. A tervezési iteráció ugyanez, csak a „kiadás” egy prototípus, a „visszajelzés” pedig egy teszt.

##### Az iteráció ciklusa

> **Megjegyzés**
>
> Kulcsgondolat

> **Megjegyzés**
>
> Egy tudatos iteráció négy lépésből áll: megfigyelés vagy lelet, az okra vonatkozó hipotézis, változtatás, majd ellenőrzés. Ha a második lépés kimarad, könnyen csak felszíni tüneteket javítunk. Ha a negyedik marad el, a módosításról csak a tervező benyomása marad.
>
> Az **iteratív tervezés** olyan módszer, amelyben a terv ismétlődő körökben, bizonyítékok alapján fejlődik. Az **iterációs ciklus** a megfigyelés, a hipotézis, a változtatás és az ellenőrzés ismétlődő sora. A **validáció** annak ellenőrzése, hogy a változtatás a várt hatást váltotta-e ki.
>
> ```
> flowchart TD
>     A["Megállapítás<br>(lelet)"] --> B["Hipotézis"]
>     B --> C["Módosítás"]
>     C --> D["Újratesztelés"]
>     D --> E["Összevetés a<br>sikerkritériummal"]
>     E -->|"nem teljesült"| B
>     E -->|"teljesült"| F["Következő kérdés"]
> ```
>
> Ha az újratesztelés azt mutatja, hogy a változtatás nem működött, ne a következő ötlettel folytasd, hanem térj vissza a hipotézishez: melyik feltevés volt téves, az ok vagy a megoldás?
>
> ### A résztvevő javaslata nem specifikáció
>
> Ne tekintsd a résztvevő javaslatát kész specifikációnak. Ha valaki azt mondja, „kellene egy chat, ahol megkérdezhetem”, kérdezd meg, milyen bizonytalanságot oldana meg. Lehet, hogy egy információ hiányzik a felületről, lehet, hogy egy lépés nem érthető, és lehet, hogy valóban emberi segítségre van szüksége egy ritka, bonyolult esetben.
>
> Kérdezz az ok felé: **Mit szeretnél ezzel elérni? Mi történt, amikor ezt kerested? Mi lett volna jobb a te szempontodból?** Ezek a kérdések a javaslat mögötti szükségletet tárják fel, ahogy a 4. fejezetben a kérés–cél–szükséglet lépcsőnél láttuk.
>
> Ha több megoldás is szóba jöhet, készíts két-három alternatívát, és próbáld ki őket ugyanazzal a feladattal. Kis mintán ez nem statisztikai összehasonlítás, de megmutatja, melyik irány ígéretesebb.
>
> ## Kompromisszumok
>
> Minden döntésnek lehet mellékhatása. A több magyarázat érthetőbbé teheti a feltételt, de zsúfolttá teheti a mobilnézetet. Egy újabb megerősítés csökkentheti a hibát, de lassíthatja a gyakori felhasználót. A kompromisszum nem kudarc; akkor veszélyes, ha rejtve marad, vagy nem kapcsolódik a feladat következményéhez.
>
> Rögzítsd, milyen értékek között választasz:
>
> - érthetőség;
> - sebesség;
> - hozzáférhetőség;
> - biztonság;
> - megvalósíthatóság;
> - költség.
>
> A „nem fért el” nem teljes indoklás. Jobb így: „Mobilon a rövid összefoglaló marad látható, a részletes feltétel lenyitható, mert a tesztben az alapinformációra volt szükség a döntéshez; a részletek megtalálhatóságát a következő körben ellenőrizzük.”
>
> Egy egyszerű összehasonlító táblázat segít láthatóvá tenni a mérlegelést; a jelek (+, ~, –) a becsült hatást mutatják.
>
> ## Példa: belépés egy mobilbankba
>
> Egy bank mobilalkalmazásában a belépéshez minden alkalommal a hatjegyű PIN-kód és egy SMS-ben érkező egyszer használatos kód kell. A tesztben és az alkalmazásbolti értékelésekben visszatérő panasz, hogy a belépés lassú, különösen akkor, ha az ügyfél csak az egyenlegét nézné meg. Egy résztvevő azt javasolja: „Legyen elég a PIN, a kódot hagyják el.”
>
> A javaslat egy valódi szükségletre mutat (gyors hozzáférés gyakori, kis kockázatú feladathoz), de a megoldás a biztonságot gyengítené. A csapat három alternatívát mérlegel:
>
> | Alternatíva | Gyorsaság | Biztonság | Hozzáférhetőség | Megvalósíthatóság | Döntés |
> |----|----|----|----|----|----|
> | A: csak PIN-kód | \+ | – | \+ | \+ | Elvetve: kockázatos |
> | B: biometrikus belépés (ujjlenyomat, arc) a regisztrált eszközön, utaláshoz külön megerősítés | \+ | \+ | ~ (nem mindenki tud vagy akar biometriát használni) | ~ | Kiválasztva, PIN-alternatívával |
> | C: egyenleg megtekintése belépés nélkül, a kezdőképernyőn | \+ | ~ | \+ | \+ | Későbbi vizsgálat (az ügyfél bekapcsolhatja) |
>
> A döntés a B változat: a gyakori, kis kockázatú feladat (egyenleg, tranzakciók megtekintése) gyors lesz, a nagyobb kockázatú (utalás új kedvezményezettnek) pedig továbbra is erős hitelesítést kér. A kompromisszumot ki is mondják: a biometriát nem használók számára a PIN megmarad, ami nekik nem gyorsít. Ezt a hozzáférhetőségi kérdést a következő körben külön vizsgálják.
>
> ## Vissza a kutatáshoz
>
> Ha az iteráció közben kiderül, hogy rosszul értettük a felhasználói célt vagy helyzetet, nem elég új gombot rajzolni. Vissza kell térni a kutatási kérdéshez. Egy szállásfoglaló oldalon például az „Akadálymentes” szűrőt alig használják. Az első ötlet az, hogy tegyék előrébb. Az interjúkból azonban kiderül, hogy a kifejezés túl tág: a mozgáskorlátozott utazók konkrét kérdésekre keresnek választ (van-e lift, milyen széles az ajtó, van-e kapaszkodó a fürdőben), és egy általános „akadálymentes” címkében nem bíznak. A jobb iteráció itt nem átrendezés, hanem az információs modell felülvizsgálata: konkrét jellemzők a szobák adatlapján, és ezek szerinti szűrés.
>
> Az iteratív folyamat tehát a probléma megfogalmazásáig is visszavihet. Ez nem kudarc, hanem a folyamat természetes része, ahogy a kettős gyémánt modelljének szaggatott nyila is mutatja (1. fejezet).
>
> ## Mikor elég? A megállás szabálya
>
> Az iterációnak nincs természetes vége, ezért előre ki kell mondani, mikor állsz meg:
>
> - a sikerkritérium teljesült a vizsgált mintán;
> - a megmaradt problémák alacsony súlyosságúak;
> - az idő vagy a keret elfogyott, és a maradékot a „következő lépések” között dokumentálod (9.3).
>
> ## Gyakori tévhitek
>
> | Állítás | Pontosítás |
> |----|----|
> | „Az iteráció annyit jelent, hogy beépítem a visszajelzéseket.” | A visszajelzés bizonyíték, nem specifikáció; az ok megértése az iteráció lényege. |
> | „Ha egy javítás után nem romlott semmi, bevált.” | Csak az ellenőrzés mutatja meg, hogy a várt hatás megvalósult-e. |
> | „A kompromisszum a tervezés kudarca.” | A kompromisszum kimondása a tervezés minőségjegye. |
>
> ## Röviden
>
> - Az iteráció ciklus: lelet → hipotézis → változtatás → ellenőrzés; a második és a negyedik lépés a legfontosabb.
> - A résztvevő javaslata mögött szükségletet keresünk; a kompromisszumokat (érthetőség, sebesség, hozzáférhetőség, biztonság, megvalósíthatóság, költség) kimondjuk és rögzítjük.
> - Az iteráció visszavihet a kutatáshoz; előre rögzítjük, mikor állunk meg.
>
> ## Ellenőrző kérdések
>
> 1.  Melyik leletedhez készíthetnél két eltérő megoldási hipotézist?
> 2.  Milyen értékek között van kompromisszum a projektedben, és hogyan indokolnád a választást?
> 3.  Miért nem fogadta el a csapat a „csak PIN” javaslatot, és milyen szükségletet szolgált mégis?
> 4.  Mikor mondanád, hogy a projektedben elég volt az iteráció?
>
> 
>
> Jegyzetek
>
> 
>
> **Egyszerűsítések és korlátok**
>
> - A banki és a szállásfoglalási példa kitalált; a banki hitelesítés valós szabályait (például az erős ügyfél-hitelesítés követelményeit) a lecke nem tárgyalja.
>
> 
>
>

### Eredmények és következő lépés

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/09/09-03-results-and-next-steps/

##### Célok

A lecke végére az eredményeket az előre rögzített sikerkritériumhoz tudod viszonyítani, a bizonyíték erejével arányosan tudsz fogalmazni, és a projekt végén olyan következő lépést tudsz kijelölni, amely valódi bizonytalanságot csökkent.

##### Miért nehéz az eredményt jól megfogalmazni?

A munka végén két ellentétes kísértés jelentkezik. Az egyik az eredmény túlértékelése („megoldottuk a problémát”). A másik az elbagatellizálása („csak egy kis teszt volt, nem érdemes mondani semmit”). A jó jelentés a kettő között halad: kimondja, mit láttunk, mit következtetünk belőle, mit nem tudunk, és mi legyen a következő lépés.

Ez nemcsak tudományos tisztesség kérdése. Az eredményekre mások döntéseket építenek: egy megrendelő pénzt, egy fejlesztőcsapat heteket. Ha túl magabiztosan fogalmazol, és az éles rendszerben kiderül, hogy a probléma megmaradt, a következő javaslatodat már nehezebben fogadják el.

##### Mit jelent az eredmény?

> **Megjegyzés**
>
> Kulcsgondolat

> **Megjegyzés**
>
> Az eredmény nem az, hogy elkészült egy új prototípus. Az a kérdés, mi változott a felhasználói feladatban. Térj vissza a korábbi sikerkritériumhoz: több résztvevő fejezte-e be a feladatot? Kevesebb volt-e a kritikus félreértés? Helyesen értelmezték-e a következményt? A megfigyelést és a következtetést külön írd le.
>
> Például: „A második kör öt résztvevője közül mind az öt helyesen mondta meg, hogy a visszaküldés elküldésre került-e.” Ez megfigyelés. „Az állapotsor és a módosított gombfelirat valószínűleg csökkentette a félreértést a vizsgált helyzetben.” Ez következtetés. Ne mondd, hogy a probléma minden felhasználónál megoldódott, ha csak egy kis prototípustesztet végeztél.
>
> ### Eredménytáblázat
>
> Az eredményeket érdemes a sikerkritériumok szerint, körönként egymás mellé tenni. A visszaküldési projekt két tesztköre után:
>
> | Sikerkritérium | Első kör | Második kör | Változás | Bizonyíték ereje |
> |----|----|----|----|----|
> | Megmondja, elküldte-e a visszaküldést | 3 / 5 | 5 / 5 | Javult | 5 fő; irányjelző |
> | Helyesen megnevezi a postaköltséget | 1 / 5 | 4 / 5 | Javult | 5 fő; irányjelző |
> | Külső segítség nélkül elindítja a visszaküldést | 3 / 5 | 3 / 5 | Nem változott | Ezen a körön nem módosítottunk |
> | Cserét kér visszatérítés helyett | – | 1 / 3 | Nyitott | Nem teszteltük eleget |
>
> Az utolsó oszlop azért fontos, mert a számok kis mintán félrevezetők lehetnek: a „3 / 5” és az „5 / 5” nem százalék, hanem megfigyelések száma. A harmadik sor is értékes: azt mutatja, hogy a változtatások nem oldottak meg mindent, és ez a következő lépés kiválasztásánál számít.
>
> ## Eredmény és korlát együtt
>
> A **kutatási korlát** olyan feltétel, amely behatárolja az eredmény érvényességi körét vagy értelmezését. A hiteles jelentés nem rejti el a korlátot. Lehet, hogy a résztvevők jártasak voltak az online vásárlásban; a prototípus nem tartalmazott valós csomagfeladást; a teszt kontrollált helyzetben zajlott; vagy csak egy eszközméretet vizsgáltál. Ezek nem érvénytelenítik a tanulást, hanem pontosítják, mire vonatkozik.
>
> Írd le azt is, mi nem változott, vagy mi romlott. Egy új magyarázat javíthatja az első használatot, de lassíthatja a rutinfeladatot. A cél nem a hibátlan történet, hanem az, hogy a következő döntéshez őszinte alap legyen.
>
> Tipikus korlátok, amelyekből válogathatsz:
>
> - kis minta (3–5 fő);
> - a résztvevők ismerősök vagy a témában jártasak;
> - prototípus, nem éles rendszer;
> - kontrollált helyzet, nem valós környezet;
> - egyetlen eszköz vagy képernyőméret;
> - nem tesztelt kivételes állapotok.
>
> ## A prototípustól az éles mérésig
>
> Egy prototípusteszt azt mutatja meg, hogy *a vizsgált résztvevők* boldogultak-e. Hogy élesben, sok ezer felhasználónál is működik-e, azt csak a bevezetés után lehet mérni. Ehhez érdemes előre kijelölni néhány mérőszámot, amelyeket a termék már ma is gyűjt, vagy gyűjthetne: például a visszaküldéssel kapcsolatos ügyfélszolgálati e-mailek száma, a félbehagyott visszaküldések aránya, a határidő után érkező panaszok. Ha ezek a bevezetés után a vártnak megfelelően változnak, az erősebb bizonyíték, mint bármely kis teszt; ha nem, új kérdés nyílik.
>
> Nagyobb forgalmú termékeknél a csapatok gyakran **A/B tesztet** is futtatnak: a felhasználók egyik része a régi, másik része az új változatot kapja, és a mérőszámokat összevetik. Ez már mérő kutatás (2. fejezet), és megfelelő mintanagyságot igényel; egy hallgatói projektben jellemzően csak javaslatként szerepel a következő lépések között.
>
> ## Következő lépés választása
>
> A következő lépés ne „továbbfejlesztés” legyen, hanem konkrét kérdéshez kötődjön. Néhány minta:
>
> | Helyzet | Javasolt következő lépés |
> |----|----|
> | A tartalmi megértés bizonytalan | Új kutatás vagy tartalmi teszt |
> | A prototípus működik, de a technikai korlát ismeretlen | Megvalósíthatósági egyeztetés a fejlesztővel (9.4) |
> | Egy magas kockázatú kivételes állapotot nem teszteltél | Annak prototípusa és tesztje |
> | Az eredmény csak egy eszközön igazolt | Kipróbálás más eszközméreten |
> | A prototípus jól teljesít | Átadás és éles mérés, előre kijelölt mérőszámokkal |
>
> Prioritásnál nézd a felhasználói hatást, a bizonytalanságot és a változtatás költségét. Nem minden ötlet következő lépés. Egy nyitott kérdés akkor fontos, ha a téves válasz érdemben megváltoztatná a megoldást vagy a szolgáltatás kockázatát.
>
> ## Példa: a visszaküldési projekt összegzése
>
> A visszaküldési projekt két tesztkör után zárul. Az összegzés nem azt mondja, hogy „kész a visszaküldés”, hanem ezt:
>
> - **Eredmény:** az elküldés és az áttekintés közötti különbség és a postaköltség szabálya érthetőbbé vált a vizsgált öt résztvevőnél (lásd a táblázatot).
> - **Ami nem változott:** a visszaküldés indításának megtalálása; erre ebben a körben nem volt változtatás.
> - **Korlátok:** öt résztvevő, mindannyian rendszeres online vásárlók; prototípus valós csomagfeladás nélkül; csak mobilnézet.
> - **Következő lépések, prioritás szerint:** (1) a visszaküldés belépési pontjának két változatát fa-teszttel és prototípussal összevetni; (2) a csere folyamatát prototípusban kipróbálni; (3) a bevezetés után a visszaküldéssel kapcsolatos ügyfélszolgálati e-mailek számát követni.
>
> ## Gyakori tévhitek
>
> | Állítás | Pontosítás |
> |----|----|
> | „Az eredmény az, hogy elkészült az új változat.” | Az eredmény a felhasználói feladatban bekövetkezett változás. |
> | „A korlát gyengíti a jelentést.” | A korlát kimondása hitelesebbé teszi, és megmutatja, mire érvényes az eredmény. |
> | „A következő lépés mindig új funkció.” | A következő lépés a legnagyobb bizonytalanságot csökkentő kérdés vizsgálata. |
>
> ## Röviden
>
> - Az eredmény a sikerkritériumhoz mért változás a felhasználói feladatban; a megfigyelést és a következtetést külön írd le, és jelezd a bizonyíték erejét.
> - A kutatási korlát az eredmény része, nem mentség; a prototípusteszt után az éles mérés adhat erősebb bizonyítékot.
> - A következő lépés konkrét bizonytalanságot csökkent, prioritás szerint.
>
> ## Ellenőrző kérdések
>
> 1.  Melyik sikerkritériumodhoz van közvetlen megfigyelésed, és milyen erős ez a bizonyíték?
> 2.  Milyen korlátot kell kimondanod az eredményed mellett?
> 3.  Milyen éles mérőszámmal ellenőriznéd a bevezetés után, hogy a változtatás működik?
> 4.  Mi lenne a következő arányos kutatási vagy tesztelési lépés, és miért éppen az?
>
> 
>
> Jegyzetek
>
> 
>
> **Egyszerűsítések és korlátok**
>
> - A visszaküldési projekt és az eredménytáblázat számai kitaláltak.
>
> 
>
>

### Átadás a fejlesztésnek

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/09/09-04-design-handoff/

##### Célok

A lecke végére tudod, mit kell egy tervnek tartalmaznia ahhoz, hogy egy fejlesztő találgatás nélkül meg tudja valósítani. Érted, mik a design tokenek, és hogyan kötik össze a tervezőeszköz változóit a kóddal, ismered a Figma fejlesztői nézetét (Dev Mode), és tudod, mit tegyél, ha a kész termék eltér a tervtől.

##### Miért külön lépés az átadás?

Egy terv akkor ér valamit, ha megépül. Az **átadás** (design handoff) az a pont, ahol a terv a tervező kezéből a fejlesztőcsapathoz kerül. A gyakorlatban ez ritkán egyetlen pillanat; jobb, ha folyamatos együttműködés. A hibák mégis gyakran itt keletkeznek. A fejlesztő a képernyőképen csak a normál állapotot látja, és nem tudja, mi történjen hibánál; a 15 és a 16 képpontos térköz közül nem tudja, melyik a szándékos; vagy kitalál egy betöltési állapotot, mert a terven nem volt.

Ez a lecke azoknak is szól, akik maguk fejlesztők. Ha te kapsz meg egy tervet, ugyanezek a kérdések segítenek megállapítani, hogy hiányos-e, és mit kérdezz vissza a tervezőtől, mielőtt egy hétig a saját feltételezéseidet építed le kódba.

##### Mi kell a fejlesztőnek?

> **Megjegyzés**
>
> Kulcsgondolat

> **Megjegyzés**
>
> A fejlesztőnek nem szép képernyőkre van szüksége, hanem a viselkedés teljes leírására: minden állapotra, minden kivételre, minden szabályra, amelyet a terv feltételez. Ami a tervben nincs leírva, azt a fejlesztő kénytelen kitalálni, és akkor a döntést már nem a tervező hozza meg.
>
> Egy jó átadási csomag tartalma:
>
> | Elem | Mit mond meg? | Honnan származik? |
> |----|----|----|
> | **User story és elfogadási feltételek** | Mit kell a felhasználónak elérnie, mikor kész | 4\. fejezet |
> | **User flow a kivételes ágakkal** | Milyen utak és döntési pontok vannak | 5\. fejezet |
> | **Képernyők minden állapottal** | Normál, betöltő, üres, hiba, siker, tiltott | 3\. és 6. fejezet |
> | **Komponensek és állapotaik** | Melyik elem melyik komponens, milyen variánssal | 6\. és 9. fejezet |
> | **Vizuális rendszer (tokenek)** | Színek, betűk, térközök nevesítve | 6.3, 8.4 |
> | **Annotációk** | Viselkedés, szabályok, szélsőséges tartalom | 6.1 |
> | **Akadálymentességi jegyzetek** | Fókuszsorrend, alternatív szöveg, címkék, szerepek | 3.2 |
> | **Mikroszövegek** | A gombok, hibaüzenetek, üres állapotok végleges szövege | 6.2 |
>
> Az annotációk különösen fontosak, mert a statikus képből nem látszanak. Tipikus kérdések, amelyekre egy annotáció válaszol:
>
> - Mi történik, ha a szöveg hosszabb, mint amire terveztünk?
> - Mi az érvényességi szabály, és mikor jelenik meg a hibaüzenet (gépeléskor, a mező elhagyásakor, beküldéskor)?
> - Mi a sorrend, ha a felhasználó Tab billentyűvel halad?
> - Mit olvas fel a képernyőolvasó egy ikonnál?
> - Mi történik a képernyővel 200%-os nagyításnál vagy a legkisebb támogatott szélességen?
>
> ## Design tokenek: a közös szótár
>
> A 6.3 leckében a színeket szerepek szerint neveztük el, a 8.4-ben pedig változókként rögzítettük őket a Figmában. A **design token** ugyanez a gondolat, a tervezőeszköztől függetlenül: a vizuális rendszer egy döntése (szín, térköz, betűméret, lekerekítés, árnyék) egy névvel, amelyet a terv és a kód ugyanúgy használ.
>
> A tokenek általában ugyanabban a két szintben épülnek fel, mint a Figma-változók:
>
> - **alaptoken** (primitív): `kék-600 = #1d4ed8`;
> - **szemantikus token:** `szín-művelet-elsődleges = {kék-600}`.
>
> A kódban a szemantikus token például egy CSS-változóvá válik:
>
> ``` css
> :root {
>   --szin-muvelet-elsodleges: #1d4ed8;
>   --terkoz-2: 16px;
> }
> .gomb-elsodleges {
>   background: var(--szin-muvelet-elsodleges);
>   padding: var(--terkoz-2);
> }
> ```
>
> Ha a márkaszín megváltozik, a tervező a Figmában, a fejlesztő a token értékénél egyetlen helyen módosít, és minden gomb követi. Ha a sötét módhoz a token egy másik értéket kap, a kód ugyanúgy átvált, ahogy a Figma-képernyő a módváltáskor. A token tehát nem egyszerűen egy szín, hanem egy **megállapodás**: a tervező és a fejlesztő ugyanazon a néven ugyanazt érti.
>
> A tokenek cseréjére a W3C keretében működő Design Tokens Community Group egy egységes, JSON-alapú formátumot dolgozott ki, hogy a tokeneket a különböző tervező- és fejlesztőeszközök ugyanabban a formában tudják beolvasni. Nagyobb csapatoknál a Figma-változókat bővítményekkel vagy a Figma programozói felületén (API) keresztül exportálják ilyen formátumba, majd automatikusan kódot generálnak belőlük.
>
> ## A Figma fejlesztői nézete
>
> A Figma külön **fejlesztői nézetet** (Dev Mode) kínál, amely a terv vizsgálatára való, nem a szerkesztésére. Ebben a fejlesztő egy elemet kijelölve látja:
>
> - a méreteket, a térközöket és az Auto Layout beállításait;
> - a használt változókat és stílusokat a nevükkel (nem csak a nyers értékkel), így a kódban is a tokent használhatja;
> - a komponens nevét és a variáns tulajdonságait;
> - a tervező annotációit és méretjelöléseit;
> - és kódrészleteket (például CSS-t) kiindulásként.
>
> A tervező a kész részeket **fejlesztésre késznek** (ready for dev) jelölheti, így a fejlesztő látja, mi végleges, és mi van még munkában. Ez sok félreértést megelőz: a fejlesztő nem egy félkész vázlatot épít meg.
>
> A generált kódrészlet kiindulópont, nem kész megvalósítás. A Figma nem tudja, hogy egy kattintható doboz a kódban gomb vagy link legyen, milyen szerepe van a képernyőolvasó számára, vagy hogyan kapcsolódik az adatokhoz. Ezeket a döntéseket az annotációk és a közös egyeztetés adják meg.
>
> ## Együttműködés, nem bedobás
>
> A rossz átadás „bedobás a kerítés fölött”: a tervező befejezi, átküldi a linket, és továbblép. A jó átadás korábban kezdődik, és később ér véget:
>
> ```
> flowchart LR
>     A["Korai egyeztetés:<br>megvalósítható-e?"] --> B["Terv<br>állapotokkal"]
>     B --> C["Átadási<br>megbeszélés"]
>     C --> D["Fejlesztés,<br>kérdések"]
>     D --> E["Tervezői ellenőrzés<br>a kész terméken"]
>     E -.->|"eltérés"| D
> ```
>
> - **Korai egyeztetés:** a fejlesztő már a wireframe-ek idején megmondhatja, mi drága vagy kockázatos (például egy valós idejű frissítés), és melyik meglévő komponens használható. Ez a hatás–kivitelezhetőség mátrix (4.3) „kivitelezhetőség” tengelyét bizonyítékká teszi.
> - **Átadási megbeszélés:** a tervező végigvezeti a fejlesztőt a flow-n, az állapotokon és a kivételeken; a fejlesztő kérdez.
> - **Tervezői ellenőrzés:** a kész terméket a tervező is végignézi a terv mellett, valódi adatokkal, mobilon és billentyűzettel is. Az eltéréseket ugyanúgy leletként írja le, mint egy tesztnél (8.3): mi tér el, mi a következménye a felhasználóra, és mennyire súlyos. Nem minden képpontnyi eltérés hiba; az a fontos, ami a feladatot, az érthetőséget vagy a hozzáférhetőséget érinti.
>
> ## Példa: egy termékkártya átadása
>
> Egy webáruház új termékkártyája (6.4) kerül fejlesztésre. Az első átadás egy képernyőkép volt négy kártyával, normál állapotban. A fejlesztő három kérdéssel jelentkezik: mi legyen, ha nincs kép; mi történjen a „Kedvencekhez” gombbal, ha a vásárló nincs bejelentkezve; és mekkora a kártyák közötti távolság, mert a képen 22 és 24 képpont is előfordul.
>
> A második átadás már teljes:
>
> - **Komponens és variánsok:** `Termékkártya` a `Készlet` (van / nincs), `Akció` (igen / nem) és `Kép` (van / hiányzik) tulajdonságokkal, mind a nyolc kombináció megrajzolva.
> - **Tokenek:** a kártyák közötti térköz `térköz/3` (24 képpont), a kártya háttere `felület/kártya`, az akciós ár `állapot/hiba`, de mellette mindig a „-20%” felirat is ott van.
> - **Annotációk:** a terméknév legfeljebb két sor, utána három pont; az egész kártya link a termékoldalra, a szív ikon külön gomb, „Hozzáadás a kedvencekhez” akadálymentes címkével; bejelentkezés nélkül a szív megnyomása bejelentkezést kér, és utána elvégzi a mentést.
> - **Elfogadási feltétel:** *Adott*, hogy a termék nincs készleten; *amikor* a vásárló megnyitja a listát; *akkor* a kártya kattintható marad, és „Jelenleg nem kapható” felirat látható rajta.
>
> A kész kártya tervezői ellenőrzésén egy eltérés derül ki: a szív ikon érintési felülete csak 16 × 16 képpont lett, mert a fejlesztő az ikon méretét vette át. Ez lelet, nem ízlés kérdése: az érintési célfelület a WCAG szerint legalább 24 × 24 CSS pixel kell legyen (3.2). A javítás egy sor kód, de csak azért derült ki, mert a tervező a kész terméket is végignézte.
>
> ## Gyakori tévhitek
>
> | Állítás | Pontosítás |
> |----|----|
> | „Az átadás egy Figma-link elküldése.” | Az átadás folyamat: korai egyeztetés, közös végigjárás és a kész termék ellenőrzése. |
> | „A fejlesztő a képből mindent lát.” | A viselkedés, az állapotok és a szabályok nem látszanak; ezeket annotálni kell. |
> | „A Dev Mode kódja kész megvalósítás.” | Kiindulópont; a szemantikát, az akadálymentességet és az adatkapcsolatot a csapat dönti el. |
> | „A kész termék eltérése mindig a fejlesztő hibája.” | Gyakran a terv volt hiányos; az eltérést leletként, közösen kell kezelni. |
>
> ## Röviden
>
> - Az átadás a viselkedés teljes leírása: story és elfogadási feltételek, flow a kivételekkel, minden állapot, komponensek, tokenek, annotációk, akadálymentességi jegyzetek és végleges szövegek.
> - A design token a vizuális rendszer egy döntése névvel, amelyet a terv (Figma-változó) és a kód (például CSS-változó) ugyanúgy használ.
> - A Figma fejlesztői nézete segít, de nem helyettesíti az együttműködést; a kész terméket a tervező is ellenőrzi, az eltérést leletként kezeli.
>
> ## Ellenőrző kérdések
>
> 1.  Milyen információ hiányozna egy fejlesztőnek, ha csak a fő képernyőid normál állapotát kapná meg?
> 2.  Mi a különbség egy alaptoken és egy szemantikus token között, és miért a szemantikusat használja a kód?
> 3.  Mire való a „fejlesztésre kész” jelölés a Figmában?
> 4.  Hogyan írnád le a kész termék és a terv közötti eltérést úgy, hogy az ne ízlésvita legyen?
>
> 
>
> Jegyzetek
>
> 
>
> **Források**
>
> - [Guide to Dev Mode (Figma Learn)](https://help.figma.com/hc/en-us/articles/15023124644247) – a fejlesztői nézet, a „ready for dev” jelölés, a méretjelölések és az annotációk, angolul.
> - [Design Tokens Community Group (W3C)](https://www.w3.org/community/design-tokens/) – a tokenek egységes cserélhető formátumán dolgozó közösségi csoport, angolul.
>
> **Egyszerűsítések és korlátok**
>
> - A Dev Mode elérhetősége a Figma-előfizetés típusától függ, a felülete változhat.
> - A CSS-példa csak a token és a kód kapcsolatát szemlélteti; valós projektben a tokeneket jellemzően automatikusan generálják.
> - A termékkártya példája kitalált.
>
> 
>
>

### Figma – Komponensek, variánsok és mini design system

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/09/09-05-figma-components-and-design-system/

##### Cél

Készíts újrahasználható komponenseket a projekted visszatérő elemeiből, szervezd a gyakori állapotokat variánsokba, és állítsd össze belőlük a mini design systemedet. A gyakorlat végére elkészül a 9. házi feladat design system-oldala.

##### Ismétlés helyett szabályrendszer

A 6. fejezetben tanultad, hogy a komponens ismétlődő szerepű, dokumentált viselkedésű felületi egység. A Figmában ezt a szemléletet közvetlenül támogatja a komponens-rendszer: egyszer megtervezed, aztán példányként használod.

A **főkomponens (main component)** az eredeti elem, amelyet egyszer terveztél meg. A belőle létrehozott **komponenspéldányok (instance-ok)** a használati helyeken jelennek meg. Ha a főkomponenst javítod, a példányok követik a változást. Ez nemcsak gyorsabb szerkesztés: csökkenti annak esélyét, hogy ugyanaz az elem másképp viselkedjen két képernyőn.

A példányokon felülírható dolgokat is megadhatsz (például a gomb szövegét), így a komponens rugalmas marad, miközben a szerkezete és a stílusa közös.

A **variáns (variant)** ugyanazon komponens értelmes állapotait és típusait rendezi egy halmazba. Egy gomb lehet alapértelmezett, lenyomott, letiltott vagy betöltési állapotban; ezek nem különálló gombok, hanem egy elem különböző helyzetei. A variánsokat **tulajdonságokkal (properties)** írjuk le: például *Típus* (elsődleges / másodlagos), *Állapot* (alap / fókusz / letiltott / betöltő).

A **design system** ennél tágabb közös nyelv: a komponensek, stílusok, elnevezések és használati szabályok együttese. Egy mini design system már akkor hasznos, ha néhány elemnél következetesen rögzíted, mire való, és mikor melyik állapotát használod.

```
flowchart TD
    A["Stílusok<br>(szín, szöveg, térköz)"] --> B["Komponensek<br>(gomb, mező, kártya)"]
    B --> C["Variánsok<br>(állapotok, típusok)"]
    C --> D["Használati szabályok<br>(mikor melyik)"]
    D --> E["Képernyők<br>(példányok)"]
```

##### Mit érdemes komponenssé tenni?

Nem minden elem érdemel komponenst. A jó jelöltek:

- legalább **háromszor** előfordulnak a képernyőidön;
- van értelmes **állapotuk** (alap, fókusz, hibás, tiltott…);
- fontos, hogy **egyformán viselkedjenek** (gomb, mező, kártya, tab bar, értesítés).

A bizonyítékalapú szemlélet itt is érvényes: azt rendszerezd, ami a projektedben valóban megjelenik. A „kicsit biztosan jó lesz később” alapú komponensek zajt keltenek.

##### Elnevezés és szervezés

Az elnevezés a design system használhatóságát döntően meghatározza. Hasznos minta a **perjeles hierarchia**: „Gomb/Elsődleges/Alap”, „Mező/Szöveg/Hibás”. A Figma a perjel mentén csoportosítja a komponenseket az eszköztárban. Néhány szabály:

- **Következetes nyelv** (végig magyarul vagy végig angolul).
- **Szerep, nem forma:** „Elsődleges művelet”, nem „Kék gomb”.
- **Egy komponens, egy dolog:** ne gyűjts össze egy komponensbe egymástól eltérő célú elemeket.

##### Feladat: a mini design system építése

1.  **Hozz létre egy „Design system” oldalt** a Figma-fájlban.
2.  **Gyűjtsd össze a visszatérő elemeket** a képernyőidről: gombok, beviteli mezők, eseménykártya, tab bar, értesítés. Írd fel, melyik hányszor fordul elő.
3.  **Készítsd el a gomb főkomponensét:** építsd fel Auto Layoutból (belső margó, térköz, felirat), használd a 8. fejezetben létrehozott színváltozókat, térközváltozókat és szövegstílusokat, és alakítsd komponenssé.
4.  **Hozz létre variánsokat:** adj hozzá legalább *elsődleges*, *másodlagos* és *tiltott* változatot, valamint a fókusz- és a lenyomott állapotot, ha releváns. Nevezd el a tulajdonságokat (Típus, Állapot).
5.  **Építsd meg a beviteli mezőt:** variánsok: alap, fókusz, kitöltött, hibás (szöveges hibaüzenettel), tiltott.
6.  **Készítsd el a további releváns elemeket:** például a jelölőnégyzet, a rádiógomb, az eseménykártya vagy a legördülő mező, a szükséges állapotokkal.
7.  **Cseréld a képernyőidet:** a meglévő képernyőkön a kézzel rajzolt elemeket cseréld komponenspéldányokra. Ellenőrizd, hogy a prototípus kapcsolatai megmaradnak-e.
8.  **Írj használati szabályokat:** minden komponens mellé 1–3 mondat: mikor használd, mikor ne, melyik állapotot mikor.
9.  **Próbáld ki a változtatást:** módosítsd egy főkomponens egy tulajdonságát (például a lekerekítést), és nézd meg, hogy az összes példány követi-e. Írd le, mit tapasztaltál.
10. **Frissítsd a döntési naplót:** melyik iterációs döntés melyik komponensben látszik? (Például egy átnevezett gomb vagy egy új állapotsor a 9.1 lecke naplóbejegyzése alapján.)
11. **Készíts elő egy képernyőt átadásra (9.4):** adj annotációkat a viselkedéshez és az akadálymentességhez (Annotate eszköz), majd a fejlesztői nézetben (Dev Mode) jelöld „fejlesztésre késznek” (Mark as ready for dev). Nézd meg a fejlesztői nézetben, hogy a kijelölt elemeknél a változók neve látszik-e, nem csak a nyers érték.
12. **Oszd meg a fájlt** az oktatóval.

##### Ellenőrzőlista

- Csak a projektben tényleg előforduló elemek vannak a rendszerben.
- A komponensek stílusokat használnak, nem egyedi értékeket.
- A variánsok tulajdonságai és nevei következetesek.
- A képernyők példányokból állnak.
- Minden komponens mellett van rövid használati szabály.
- Legalább egy képernyő annotálva és fejlesztésre késznek jelölve.

##### Tanulási források

- [Create and use variants](https://help.figma.com/hc/en-us/articles/360056440594-Create-and-use-variants) – Figma Learn
- [Create components to reuse in designs](https://help.figma.com/hc/en-us/articles/360038663154-Create-components-to-reuse-in-designs) – Figma Learn
- [Guide to Dev Mode](https://help.figma.com/hc/en-us/articles/15023124644247) – Figma Learn

> **Megjegyzés**
>
> Jegyzetek

**Források és továbbolvasás**

- A Figma súgólinkjei és funkciónevei változhatnak; ha egy hivatkozás nem működik, keress rá a Figma Learn oldalán a témára.
- A fejlesztői nézet (Dev Mode) elérhetősége a Figma-csomagtól függ; ha nem érhető el, a 11. lépésben elég az annotáció.

### Házi feladat – Iteráció, komponensek és mini design system

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/09/09-00-homework/

Iteráld a prototípust a 8. házi feladat tesztjei alapján, majd rendszerezd a véglegesedő felület visszatérő elemeit Figma-komponensekké, és építs belőlük kicsi, használható design systemet. A rendszer tükrözze a tesztek alapján elvégzett lényeges javításokat.

##### Leadandó

- megosztható Figma-link;
- döntési napló legalább három lényeges iterációról: bizonyíték (lelet), hipotézis, módosítás, elvetett alternatíva, várt hatás és nyitott kérdés;
- az ellenőrzés eredménye legalább egy módosításra (újratesztelés vagy más bizonyíték), a sikerkritériumhoz viszonyítva, a korlátok kimondásával;
- külön, áttekinthető oldal vagy frame a mini design systemnek;
- újrahasználható gombok legalább elsődleges, másodlagos és letiltott állapotban;
- inputmezők alap-, fókusz- és hibaállapotban;
- további releváns elemek (például checkbox, rádiógomb, kártya vagy legördülő mező);
- variánsok a releváns állapotokhoz;
- egy kiválasztott képernyő átadásra előkészítve: minden állapota, annotációk a viselkedésről és az akadálymentességről, a használt változók nevei, „fejlesztésre kész” jelöléssel (ha a Figma-csomagod ezt lehetővé teszi);
- javasolt következő lépés, amely konkrét bizonytalanságot csökkent.

##### Értékelési szempontok

- A hipotézis a leletből következik, és ellenőrizhető.
- A döntési naplóban látszik a bizonyíték, az alternatíva és a kompromisszum.
- Az eredmény arányos a bizonyítékkal, a korlátok ki vannak mondva.
- Csak olyan komponensek szerepelnek, amelyek a projekt képernyőin valóban előfordulnak.
- A névadás és a csoportosítás következetes, a rendszer más képernyőkön is újrahasználható.
- Az átadásra előkészített képernyőből egy fejlesztő találgatás nélkül meg tudná állapítani az állapotokat és a szabályokat.

---

## 10. fejezet — Projektprezentáció és portfólió

### Projektprezentáció és portfólió

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/10/10-00-overview/

A jó bemutató nem a képernyők felsorolása, hanem egy ellenőrizhető design story: helyzet, bizonyíték, döntés, eredmény és tanulság. A fejezet a bizonyítékok, a bemutató szerkezete és vizuális narratívája, a portfólióeset és a reflexió szerepét mutatja be a projekt bemutatásában. A gyakorlati lecke megmutatja, hogyan állítható össze és adható elő a prezentáció Figmában vagy FigJamben.

- [Design story és bizonyíték](https://pte-mik.github.io/info/ux-ui-hu/content/10/10-01-design-story-and-evidence/)
- [Bemutató szerkezete és vizuális narratíva](https://pte-mik.github.io/info/ux-ui-hu/content/10/10-02-presentation-structure-and-visual-narrative/)
- [Portfólióeset és reflektív lezárás](https://pte-mik.github.io/info/ux-ui-hu/content/10/10-03-portfolio-case-and-reflection/)
- [Figma – A projekt bemutatása](https://pte-mik.github.io/info/ux-ui-hu/content/10/10-04-figma-presenting-your-project/)

### Design story és bizonyíték

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/10/10-01-design-story-and-evidence/

##### Célok

A lecke végére a projektet nem képernyők felsorolásaként, hanem ellenőrizhető tervezési történetként tudod bemutatni. Meg tudod különböztetni az állítást, a bizonyítékot, a döntést és az eredményt, és a bizonyíték erejével arányosan tudsz fogalmazni.

##### Miért nem elég megmutatni a képernyőket?

A félév végén van egy kész prototípusod, és kézenfekvő, hogy végigmutasd. A közönség azonban a végeredményből nem látja, mit tudsz: a tervezői munka lényege a döntések mögötti gondolkodás. Ha csak a képernyőket látják, az olyan, mintha egy szakács csak a kész ételt mutatná, a receptet és a kóstolásokat nem. A közönség ilyenkor csak ízlésről tud véleményt mondani („tetszik a kék”), a munkád valódi minőségéről nem.

A design story azt teszi láthatóvá, **miért ez a megoldás a vizsgált helyzetben.** Ez nemcsak a félév végi bemutatón számít. Egy munkahelyen a tervezőnek rendszeresen meg kell győznie a megrendelőt, a vezetést vagy a fejlesztőcsapatot arról, hogy egy változtatás megéri a ráfordítást; ezt bizonyítékkal alátámasztott történettel lehet, nem képernyőképekkel.

##### A design story szerkezete

> **Megjegyzés**
>
> Kulcsgondolat

> **Megjegyzés**
>
> Egy erős projektbemutató egy egyszerű kérdésre válaszol: **miért ez a megoldás a vizsgált helyzetben?** A történet a felhasználóval és a problémával kezdődik, nem a Figma-fájl első képernyőjével. Utána a kutatási bizonyíték, a tervezési döntés, a kipróbálás és az eredmény következik. A végén nem az a tanulság, hogy „elkészült”, hanem az, hogy mit tanultál, mi változott, és mi maradt nyitva.
>
> A **tervezési történet** (design story) a probléma, a bizonyíték, a döntés és az eredmény összefüggő bemutatása. A **tervezési indoklás** (design rationale) annak rövid, bizonyítékkal alátámasztott magyarázata, hogy miért éppen ezt az elrendezést, címkét vagy interakciót választottad. A kettő összetartozik: az indoklás a történet egy-egy „mert”-je. Ha vezettél döntési naplót (9.1), az indoklások nagy része már le van írva.
>
> Az állítás legyen konkrét. „A felhasználók nehezen találták meg a visszaküldést” helyett mondd meg, milyen feladatban, hány vizsgált résztvevőnél, milyen viselkedésben jelent meg ez. A bizonyíték lehet idézet, megfigyelés, user flow, előtte–utána képernyő vagy tesztlelet. Egyetlen erős, releváns bizonyíték többet ér, mint sok dekoratív képernyőkép.
>
> ## Bizonyíték, döntés, eredmény
>
> Ne hagyj logikai ugrást. Ha egy kutatási idézetből közvetlenül új funkció következik, magyarázd el, hogyan értelmezted az idézetet. A lánc négy láncszeme:
>
> | Láncszem | Mit mutat? | Példa |
> |----|----|----|
> | **Megfigyelés** | Mit láttál vagy hallottál | Öt résztvevőből kettő az összefoglaló oldalon bezárta az oldalt, mert azt hitte, kész |
> | **Insight** | Mit jelent ez | Az áttekintés és az elküldés nem különbözik eléggé egymástól |
> | **Döntés** | Mit változtattál | Állapotsor („Még nem küldted el”) és egyértelmű gombfelirat |
> | **Eredmény** | Mi lett a hatás | A második körben mind az öt résztvevő helyesen mondta meg, hogy elküldte-e |
>
> Ez a lánc teszi szakmailag követhetővé a bemutatót. Ha bármelyik láncszem hiányzik, a hallgatóság érezni fogja: megfigyelés nélkül a döntés önkényesnek tűnik, eredmény nélkül pedig csak ígéret.
>
> Ne állíts többet, mint amit a bizonyíték megenged. Kis tesztből beszélj „a vizsgált résztvevőkről”, ne „minden felhasználóról”. Ha egy változás még nincs tesztelve, nevezd hipotézisnek, ne eredménynek. Ez nem gyengíti a történetet, hanem hitelessé teszi: a tapasztalt hallgató ugyanis rögtön észreveszi, ha öt résztvevőből általános igazságot próbálsz levezetni.
>
> ## Mit érdemes megmutatni?
>
> Az **artefaktum** a tervezési folyamat kézzelfogható dokumentuma vagy kimenete. Olyan artefaktumot válassz, amely egy döntést magyaráz:
>
> - rövid kutatási összegzés vagy egy beszédes idézet;
> - persona vagy helyzetleírás;
> - user journey vagy user flow;
> - low-fi vázlat és a belőle született finomítás (előtte–utána);
> - prototípus-részlet;
> - tesztjegyzet és lelet;
> - iteráció a döntési naplóból.
>
> Nem kell a teljes munkafolyamatot kivetíteni. Egy képernyő akkor hasznos, ha megmutatja, melyik problémára válaszol, és miből látszik, hogy a válasz működik, vagy még bizonytalan. Az **előtte–utána** összevetés különösen erős, ha a két képernyő mellett ott van a bizonyíték is, amely a változtatást kiváltotta.
>
> ## Egy hosszú projekt sűrítése
>
> A féléves munka sok szálból áll; a bemutatóba csak a **főszál** kerül. Szűrőkérdések:
>
> 1.  Megváltoztatott ez egy döntést? Ha nem, valószínűleg nem kell.
> 2.  Szükséges a fő állítás megértéséhez?
> 3.  Van mögötte bizonyíték, vagy csak szép?
>
> Amit kihagysz, az mehet a mellékletbe. A főszál általában ezt a sorrendet követi:
>
> ```
> flowchart TD
>     A["Probléma és kontextus"] --> B["Kutatási bizonyíték"]
>     B --> C["Tervezési döntés"]
>     C --> D["Prototípus és teszt"]
>     D --> E["Eredmény és korlátok"]
>     E --> F["Következő lépés"]
> ```
>
> Hasznos gyakorlat a főszál megtalálására, ha a projektet három mondatban foglalod össze: mi volt a probléma, mit változtattál a bizonyítékok alapján, és mi lett az eredménye. Ha ez nem megy, a bemutató sem lesz követhető.
>
> ## Példa: a visszaküldési projekt története
>
> A 8–9. fejezetben megismert webáruházi visszaküldési projekt rövid design storyja így hangozhat:
>
> „A bolt ügyfélszolgálata sok kérdést kapott a visszaküldésről. Az első tesztben öt résztvevőből kettő úgy zárta be a folyamatot, hogy azt hitte, elküldte a visszaküldést, és négyen tévesen ingyenesnek gondolták. Az összefoglaló oldalra állapotsort és egyértelmű gombfeliratot tettünk, a postaköltséget pedig a visszaküldés okához szabva jelenítettük meg. A második körben mind az öt résztvevő tudta, elküldte-e a kérést, és négyen helyesen nevezték meg a költséget. A visszaküldés indításának megtalálása viszont nem javult; ez a következő kör kérdése.”
>
> Ez rövid design story: helyzet, bizonyíték, döntés, eredmény és korlát. A design rationale ebből a „mert” rész: *az összefoglaló oldal megmaradt, és nem kapott megerősítő ablakot, mert a résztvevők szívesen ellenőrizték rajta a visszaküldött tételeket, a megerősítő ablak pedig riasztási vakságot okozhat.*
>
> ## Gyakori tévhitek
>
> | Állítás | Pontosítás |
> |----|----|
> | „Ha minden képernyőt megmutatok, alapos vagyok.” | Az alaposság a döntések indoklásában látszik, nem a képernyők számában. |
> | „A kudarcot ne mutassam meg.” | Egy elvetett alternatíva vagy egy nyitott kérdés hitelesebbé teszi a történetet. |
> | „A design story kitalált mese.” | Éppen ellenkezőleg: minden állítása bizonyítékhoz kötött. |
>
> ## Röviden
>
> - A design story a probléma, a bizonyíték, a döntés és az eredmény összefüggő bemutatása; az indoklás ennek „mert”-je, és a döntési naplóból származik.
> - A lánc megfigyelés → insight → döntés → eredmény; ne legyen benne logikai ugrás, és a bizonyíték erejével arányosan fogalmazz.
> - Csak a főszálat mutasd meg; a döntést nem változtató részletek mehetnek a mellékletbe.
>
> ## Ellenőrző kérdések
>
> 1.  Mi a projekted hárommondatos összefoglalója: probléma, változtatás, eredmény?
> 2.  Melyik bizonyíték támasztja alá a legfontosabb döntésedet?
> 3.  Hol van logikai ugrás a jelenlegi bemutatódban, és mi hiányzik belőle?
> 4.  Melyik képernyőt hagyhatod ki, mert nem magyaráz döntést?
>
> 
>
> Jegyzetek
>
> 
>
> **Egyszerűsítések és korlátok**
>
> - A visszaküldési projekt a 8–9. fejezet kitalált példájának folytatása.
>
> 
>
>

### Bemutató szerkezete és vizuális narratíva

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/10/10-02-presentation-structure-and-visual-narrative/

##### Célok

A lecke végére rövid, követhető projektprezentációt tudsz felépíteni, amelyben minden dia egyetlen fő állítást szolgál. Tudatosan választasz képet, szöveget és élő prototípusbemutatót, és nem a teljes munkafájl bejárását tekinted prezentációnak.

##### Miért más a prezentáció, mint a dokumentum?

Egy dokumentumot az olvasó a saját tempójában, visszalapozva olvas. A prezentációt a közönség a te tempódban hallja, és nem tud visszalapozni. Ezért a prezentációnak egyszerűbbnek, rendezettebbnek és lassabban haladónak kell lennie, mint egy dokumentumnak. A néző egyszerre olvas és hallgat; ha a dián sok a szöveg, az egyiket elveszíti, általában a te mondandódat.

A prezentáció ugyanakkor erősebb is lehet egy dokumentumnál: élőben megmutathatod a prototípust, hangsúlyozhatsz, és rögtön válaszolhatsz a kérdésekre. Ebben a leckében azt nézzük meg, hogyan használd ki ezt anélkül, hogy a közönség elveszne.

##### Egy történet, nem dokumentumtár

> **Megjegyzés**
>
> Kulcsgondolat

> **Megjegyzés**
>
> Egy 5–10 perces prezentációban nincs hely minden megjegyzésnek, döntésnek és képernyőnek. Válaszd ki a történet gerincét: ki a felhasználó, mi a probléma, mit mutatott a kutatás, hogyan változtatta meg ez a tervet, mit teszteltél, mi lett az eredmény. A közönségnek minden pillanatban tudnia kell, miért lát egy diát, és hogyan kapcsolódik az előzőhöz.
>
> A **vizuális narratíva** a képek, a szöveg és a sorrend által közvetített összefüggő történet. Egy dián egy fő állítás legyen. A túl sok szöveg általában azt jelzi, hogy a beszélő jegyzete került a vászonra. A dia támogassa a mondanivalót: egy idézet, egy flow-részlet vagy egy előtte–utána összevetés gyakran többet mond, mint egy felsorolás. A részleteket szóban egészítsd ki, ne apró betűvel.
>
> Itt is érvényes mindaz, amit a vizuális hierarchiáról és a tipográfiáról tanultál (6.2, 6.3). Egy diának is van hierarchiája: mi az első, amit a néző észrevesz? A hunyorításos próba itt is működik.
>
> ### Egy jó dia anatómiája
>
> | Elem | Szabály |
> |----|----|
> | **Cím** | Az állítás, nem a téma: „Öt résztvevőből kettő azt hitte, kész” a „Teszteredmények” helyett |
> | **Vizuális bizonyíték** | Egy idézet, ábra vagy képernyőrészlet, kiemelve a lényeges részt |
> | **Szöveg** | Legfeljebb pár sor; kulcsszavak, nem bekezdések |
> | **Kontraszt, olvashatóság** | A terem utolsó sorában ülő is lássa; a kivetítő gyengébb kontrasztot ad, mint a monitorod |
> | **Következetesség** | Az azonos szerepű diák azonos elrendezésűek |
>
> Az **állításcím** talán a legerősebb eszköz. Ha minden dia címe egy teljes mondat, és a címeket egymás alá írod, az maga a történet. Ha a címek sorából nem rajzolódik ki a történet, a diák sorrendjével vagy a kiválasztásukkal van baj.
>
> ## Javasolt szerkezet
>
> 1.  **Helyzet, célfelhasználó és probléma.**
> 2.  **Kutatási bizonyíték és insight.**
> 3.  **Feladatfolyam vagy tervezési elv.**
> 4.  **A prototípus kulcsmegoldása.**
> 5.  **Teszt és lelet.**
> 6.  **Iteráció, eredmény, korlát és következő lépés.**
>
> Ez nem kötelező diaszám, hanem logikai sorrend. Ha egy bizonyíték nem változtatott meg egy döntést, valószínűleg nem kell a fő történetbe. Ha egy megoldás fontos, de nincs mögötte bizonyíték, nevezd kísérletnek vagy nyitott hipotézisnek.
>
> Időkeret: egy dia átlagosan 45–60 másodperc. Egy ötperces előadáshoz így 5–7 dia, egy tízperceshez 8–12 elég. Mindig inkább kevesebbet, de jól mutass. A próbaelőadás elengedhetetlen: hangosan, órával a kezedben, mert a fejben elmondott előadás mindig rövidebbnek tűnik a valóságosnál.
>
> ## Élő prototípus bemutatása
>
> Az **élő demo** a prototípus vagy a termék feladatközpontú, valós idejű bemutatása. Erős, de kockázatos: egy linkhiba, egy lassú betöltés vagy egy váratlan állapot könnyen elviszi a figyelmet. Szabályok:
>
> - **Csak azt a rövid feladatot mutasd meg,** amely a történet kulcsdöntését bizonyítja.
> - **Legyen előre kipróbált útvonalad** és **tartalékod** (képernyőkép vagy rövid felvétel), ha a link nem működik.
> - **Ne a Figma-keretek között navigálj,** hanem a felhasználói feladaton vezesd végig a közönséget („Kiderült, hogy a pulóver kicsi…”).
> - **Mondd el, mit fog látni,** mielőtt elindítod; utána foglald össze, mit láttatok.
> - **Időzítsd:** a demó legfeljebb 1–2 perc.
>
> ## Kérdések kezelése
>
> Készülj a kérdésekre. A leggyakoribbak: „Miért nem X-et csináltad?” és „Hány emberrel teszteltél?”. Mindkettőre a döntési naplóban és a korlátok között van a válasz. Ha a válasz „nem tudom”, mondd ki, és javasolj módot arra, hogyan derítenéd ki. A „ezt nem vizsgáltuk, de egy fa-teszttel két nap alatt kideríthető” sokkal meggyőzőbb, mint egy rögtönzött magyarázat.
>
> ## Példa: a visszaküldési projekt bemutatójának vázlata
>
> Egy hétperces bemutató diái, állításcímekkel:
>
> 1.  „A vásárlók nem tudják, elküldték-e a visszaküldést” – helyzet és probléma, egy ügyfélszolgálati e-mail idézetével.
> 2.  „Öt résztvevőből kettő az összefoglalónál bezárta az oldalt” – a tesztmegfigyelés és egy idézet.
> 3.  „Az áttekintés és az elküldés ugyanúgy nézett ki” – előtte–utána kép, a módosított gombfelirattal és az állapotsorral.
> 4.  *Demó:* „Kiderült, hogy a pulóver kicsi…” – 90 másodperc, tartalék képernyőképekkel.
> 5.  „A második körben mind az öt résztvevő tudta, hol tart” – az eredménytáblázat a korlátokkal.
> 6.  „A visszaküldés indítását még mindig nehéz megtalálni” – nyitott kérdés és a következő lépés.
>
> Ha a hat címet egymás alá írod, maga a történet olvasható ki belőlük. A részletek (döntési napló, leletek, tokenlista) a mellékletbe kerülnek.
>
> ## Gyakori tévhitek
>
> | Állítás | Pontosítás |
> |----|----|
> | „Minél több képernyő, annál alaposabb a bemutató.” | A részletesség nem azonos a követhetőséggel. |
> | „A dizájn beszél magáért.” | Döntési indoklás és bizonyíték nélkül a közönség csak ízlésről tud véleményt mondani. |
> | „A dia legyen tele, hogy lássák, mennyit dolgoztam.” | A tömör dia az érthetőséget szolgálja; a munka mennyiségét a döntések minősége mutatja. |
>
> ## Röviden
>
> - A prezentáció egyszerűbb és lassabb, mint egy dokumentum; egy dián egy állítás van, a cím maga az állítás, a vizuális elem a bizonyíték.
> - A szerkezet: probléma → bizonyíték → döntés → prototípus → teszt → eredmény és korlát; az állításcímek sorából kiolvasható a történet.
> - Az élő demó rövid, előre kipróbált, és van tartaléka.
>
> ## Ellenőrző kérdések
>
> 1.  Ha a diáid címét egymás alá írod, kiolvasható belőlük a történet?
> 2.  Melyik dia mutatja a legerősebb bizonyítékodat, és mit tesz a legerősebbé?
> 3.  Mit mutatsz meg élőben, miért pont azt, és mi a tartalékod?
> 4.  Melyik részletet érdemes inkább a mellékletbe tenni?
>
> 
>
> Jegyzetek
>
> 
>
> **Egyszerűsítések és korlátok**
>
> - Az időkeretek tapasztalati értékek; a pontos időbeosztás a bemutató formájától függ.
> - A visszaküldési projekt a 8–9. fejezet kitalált példájának folytatása.
>
> 
>
>

### Portfólióeset és reflektív lezárás

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/10/10-03-portfolio-case-and-reflection/

##### Célok

A lecke végére a kurzusprojektet portfólióesetté tudod alakítani úgy, hogy látszódjon a folyamat, a saját szereped, a bizonyítékok és a tanulságok. Érted, hogy a reflexió nem önigazolás vagy önostorozás, hanem a következő szakmai döntést segítő elemzés.

##### Miért más a portfólióeset, mint a prezentáció?

A prezentáció élő, egy adott közönségnek szól, és te ott vagy mellette, hogy elmagyarázd. A portfólióeset **önállóan olvasható**: egy leendő munkaadó vagy megrendelő néhány perc alatt átfutja, és nincs ott senki, akit megkérdezhetne. Ezért több kontextus, pontosabb szerepleírás és világosabb szerkezet kell hozzá. A portfólióeset a design story írott, önálló változata, a saját szereppel kiegészítve.

Ez a lecke azoknak is hasznos, akik nem tervezőként, hanem fejlesztőként helyezkednek el. Egy fejlesztői portfólióban vagy állásinterjún is sokat ér, ha meg tudod mutatni, hogy érted, miért épül egy felület úgy, ahogy, és hogy tudsz bizonyítékokkal érvelni egy megoldás mellett.

##### Mitől jó egy portfólióeset?

> **Megjegyzés**
>
> Kulcsgondolat

> **Megjegyzés**
>
> A portfólióeset nem képernyőgaléria. Azt mutatja meg, milyen problémát oldottál meg, milyen korlátok között dolgoztál, milyen felelősséget vállaltál, milyen bizonyítékot gyűjtöttél, és hogyan változott a megoldás a tanulás hatására. A végső látvány fontos, de a munka minősége csak a döntési folyamatból érthető.
>
> A **portfólióeset** egy projekt problémáját, folyamatát, döntéseit és eredményét bemutató szakmai esettanulmány. Légy pontos a saját szerepeddel. Egyéni projektben is lehetnek külső szabályok, források vagy résztvevők; csoportmunkánál különösen fontos, hogy ne tulajdoníts magadnak olyan döntést, amelyet más hozott. Írd le az idő-, technikai és kutatási korlátokat is, mert ezek adják a döntések valós kontextusát.
>
> ## Az esetleírás javasolt szerkezete
>
> 1.  **Kontextus, szerep és korlátok:** milyen projekt volt, mennyi ideig tartott, mi volt a te szereped.
> 2.  **Felhasználói probléma és cél:** a problémaállítás és a sikerkritérium.
> 3.  **Kutatás és insightok:** módszer, a résztvevők száma, a fő insightok.
> 4.  **Tervezési folyamat, kulcsdöntések és prototípus:** a legfontosabbak a döntési naplóból.
> 5.  **Teszt, iteráció és eredmény:** megfigyelések, változtatások, eredmény a korlátokkal.
> 6.  **Tanulság, nyitott kérdés és következő lépés.**
>
> Minden szakaszban inkább egy-két erős, ellenőrizhető példát adj, mint általános állításokat. Anonimizáld a résztvevőket, és ne publikálj érzékeny adatot vagy engedély nélküli képernyőképet. Ha egy valós szervezetnek dolgoztál, kérdezd meg, mit mutathatsz meg nyilvánosan; ha a teljes munka nem publikálható, a folyamatot és a döntéseket általánosítva akkor is be lehet mutatni.
>
> ### Hosszúság és hangnem
>
> Egy jó portfólióeset 3–5 perc alatt végigolvasható. Rövid mondatok, állításcímek („Az áttekintés és az elküldés összemosódott”), képek feliratokkal. A hangnem tárgyszerű, első személyű („Ezt a döntést hoztam, mert…”), de nem dicsekvő. Az olvasó nagy valószínűséggel először csak a címeket és a képeket futja át (6.2: pásztázás), ezért ezeknek önmagukban is el kell mondaniuk a történet vázát.
>
> A portfólióeset maga is egy felület, amelyet tervezel. Érvényes rá mindaz, amit a hierarchiáról, a tipográfiáról és az akadálymentességről tanultál: a képeknek legyen alternatív szövege, a szöveg legyen kontrasztos, és mobilon is olvasható legyen.
>
> ## Reflektálni a bizonyíték alapján
>
> A **szakmai reflexió** a döntések és a tanulási folyamat konkrét, bizonyítékhoz kötött értelmezése. A jó reflexió konkrét: „Az első interjúkban túl hamar a saját ötletemről kérdeztem, ezért az első insightok gyengék voltak. A későbbi interjúkban múltbeli példákra kérdeztem, így jobban megértettem a döntési helyzetet.” Ez nem a hiba beismerése miatt érdekes, hanem azért, mert megmutatja, hogyan változott a munkamódszered.
>
> Egy egyszerű keret a reflexióhoz:
>
> 1.  **Mi történt?** (tények, bizonyíték)
> 2.  **Mit tanultam belőle?** (konkrét tanulság)
> 3.  **Mit csinálnék másképp, és hogyan?** (gyakorlati következő lépés)
>
> Ne írd, hogy „legközelebb mindent jobban csinálnék”. Válassz egy-két nagy hatású tanulságot, és nevezd meg a következő gyakorlati lépést. Lehet ez korábbi tesztelés, célzottabb résztvevő-toborzás, akadálymentességi ellenőrzés már a wireframe-eknél, vagy egy technikai korlát korábbi egyeztetése a fejlesztővel.
>
> ## Példa: egy parkolóalkalmazás portfólióesete
>
> Egy hallgató a félév során egy városi parkolóalkalmazás parkolásindítási folyamatát tervezte újra (a 6.1 lecke példájához hasonlóan). A portfólióesete vázlata:
>
> - **Kontextus és szerep:** egyéni kurzusprojekt, 12 hét; kutatás, tervezés és tesztelés egyedül, a megrendelő szerepét az oktató játszotta. Korlát: a valós alkalmazás adataihoz nem fért hozzá.
> - **Probléma:** a sofőrök az autó mellett állva nem tudják gyorsan és biztosan megállapítani, melyik zónában állnak, ezért lassan indítják a parkolást, vagy rossz zónát választanak.
> - **Kutatás:** öt interjú és két megfigyelés valódi parkoláskor; a fő insight, hogy a sofőr a döntés pillanatában nem térképet akar nézni, hanem azt, hol áll most, és mennyibe kerül.
> - **Kulcsdöntés:** a térkép helyett a felismert zóna és az óradíj került a kezdőképernyőre, pontatlan helymeghatározásnál megerősítést kérve. Az elvetett alternatíva (nagyobb térkép, kiemelt zónahatárokkal) és az indok a döntési naplóból.
> - **Eredmény:** a második tesztkörben öt résztvevőből öt egy percen belül indított parkolást (korábban kettő); egy résztvevő a megerősítő kérdést nem értette. Korlát: csak városi utcai parkolást teszteltünk, parkolóházat nem.
> - **Reflexió:** „Az első prototípust túl részletesen, színekkel készítettem el, és a résztvevők a színekről beszéltek, nem a zónáról. A második körben szürke vázlattal dolgoztam, és sokkal több szerkezeti visszajelzést kaptam. Legközelebb az első körben szándékosan low-fi prototípust tesztelek.”
>
> A portfólióeset nem azt állítja, hogy „újraterveztem a parkolóappot”. Megmutatja az insightot, a döntést, a tesztmegfigyelést (kis mintán), és azt is, ami nyitott maradt. Ez hitelesebb, mint egy hibátlannak beállított végtermék, és egy tapasztalt olvasó pontosan ezt keresi benne.
>
> ## Gyakori tévhitek
>
> | Állítás | Pontosítás |
> |----|----|
> | „A portfólióban csak a szép végeredmény számít.” | A munkaadó a gondolkodásodat és a döntéseidet keresi. |
> | „A reflexió önkritika vagy dicséret.” | Konkrét, bizonyítékhoz kötött értelmezés, amely a következő döntést segíti. |
> | „A csoportmunkát is bemutathatom a sajátomként.” | Mindig pontosan jelöld a saját szerepedet. |
>
> ## Röviden
>
> - A portfólióeset önállóan olvasható esettanulmány: probléma, folyamat, döntés, eredmény és a saját szereped, kevés, de erős és ellenőrizhető példával.
> - Maga is egy megtervezett felület: állításcímek, feliratozott képek, akadálymentes és mobilon is olvasható forma; anonimizálj, és ne publikálj érzékeny adatot.
> - A reflexió konkrét: mi történt, mit tanultál, és mit csinálnál másképp a következő projektben.
>
> ## Ellenőrző kérdések
>
> 1.  Mit tudhat meg rólad egy olvasó a végső képernyőkön túl?
> 2.  Melyik korlát befolyásolta a legfontosabb döntésedet, és hogyan írnád le?
> 3.  Melyik konkrét tanulság változtatná meg a következő projekted első hetét?
> 4.  Milyen adatot vagy képet kell anonimizálnod, és mit nem mutathatsz meg nyilvánosan?
>
> 
>
> Jegyzetek
>
> 
>
> **Egyszerűsítések és korlátok**
>
> - A parkolóalkalmazás portfólióesete kitalált.
>
> 
>
>

### Figma – A projekt bemutatása

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/10/10-04-figma-presenting-your-project/

##### Cél

Állítsd össze a projekt rövid, követhető prezentációját Figmában vagy FigJamben, és próbáld ki az előadás menetét az élő prototípussal együtt. A gyakorlat végére elkészül a 10. házi feladat prezentációja.

##### A Figma mint prezentációs eszköz

A Figmában és a FigJamben egy **frame** egy dia lehet. A frame-eket sorrendbe állítva a **Presentation view** (bemutató nézet) diák sorozataként mutatja őket. Előnyei: a tervfájl és a prezentáció egy helyen van, a képernyők és a prototípus közvetlenül beágyazhatók, és az utolsó pillanatban is módosítható minden. Hátránya: nem dedikált prezentációs program, ezért a sablonok, az animációk és a jegyzetek kevésbé fejlettek; ha ez gond, a vázlat Figmában is készülhet, de a végleges diákat más eszközben állíthatod össze.

Alapszabályok:

- **Egy frame, egy dia:** azonos méretű frame-ek (például 1920 × 1080).
- **Egységes elrendezés:** a cím mindig ugyanott, ugyanazzal a stílussal; használd a 8. fejezetben létrehozott szövegstílusokat és színeket.
- **Beágyazott prototípus:** a Figma-fájl prototípus-nézetét a prezentáció mellett külön ablakban is megnyithatod; a prototípus-linket tartsd kéznél.
- **Jegyzetek:** a mondandódat külön helyen (például a frame mellé tett szövegdobozban, a vásznon) tartsd, ne a diára írd.

##### Feladat: a 10. házi feladat prezentációja

1.  **Hozz létre új fájlt vagy új oldalt** „Prezentáció” néven.
2.  **Írd meg a fő állítást** egy mondatban (a 10. fejezet első leckéje), és a hat blokkot (probléma, kutatás, döntés, prototípus, teszt, következő lépés), mint diavázlat: egy blokk, egy dia (vagy kettő).
3.  **Hozz létre egyforma frame-eket** a diáknak. Állíts be egy címstílust, egy törzsszöveg-stílust és egy színsémát.
4.  **Töltsd fel a diákat bizonyítékkal:** idézet, megfigyelés, ábra, előtte–utána képernyők. A cím legyen az állítás.
5.  **Helyezz be a kulcsképernyőket,** és jelöld nyíllal vagy kiemeléssel, mire kell figyelni.
6.  **Készíts egy eredmény-diát** táblázatban (a sikerkritérium, az első és a második kör, a minta mérete és a korlát).
7.  **Készíts záró diát:** tanulságok, nyitott kérdések, következő lépés.
8.  **Készíts tartalék diát** az élő demóhoz: 3–4 képernyőkép a kulcsflow-ról.
9.  **Próbáld ki a Presentation view-t,** és járd végig a teljes bemutatót időzítéssel. Mérd az időt; ha túl hosszú, vágj.
10. **Próbáld ki az élő demót:** nyisd meg a prototípust a kezdőképernyőn, és vezesd végig a feladatot. Győződj meg arról, hogy a link bármely eszközön működik.
11. **Kérj visszajelzést** egy hallgatótársadtól: mi volt a fő állítás, mi nem volt érthető?
12. **Írj önreflexiót** (rövid szöveg, a 10. fejezet portfólió-leckéjének keretével), és ha szeretnéd, készítsd el a portfólióeset vázlatát.
13. **Oszd meg a fájlt** és a prototípus-linket az oktatóval.

##### Ellenőrzőlista

- Minden dia egy fő állítást szolgál, a cím az állítás.
- A bizonyítékok a diákon vannak, a mondandó a jegyzetben.
- A teljes bemutató belefér az időkeretbe.
- Az élő demóhoz van előre kipróbált útvonal és tartalék.
- Az eredmény a korlátokkal együtt szerepel.

##### Tanulási források

- [Figma Learn – hivatalos súgó](https://help.figma.com/): keress rá a „Present” és „Presentation view” kifejezésekre

> **Megjegyzés**
>
> Jegyzetek

**Források és továbbolvasás**

- A Figma felületének elnevezései változhatnak; a súgó aktuális szövegét érdemes ellenőrizni.

### Házi feladat – Projektprezentáció

> Forrás: https://pte-mik.github.io/info/ux-ui-hu/content/10/10-00-homework/

Készíts 5–10 perces, FigJam- vagy Figma-alapú projektprezentációt. Ne a képernyők listáját mutasd be, hanem a problémától a kutatáson és döntéseken át a végső prototípusig vezető, bizonyítékokra épülő történetet.

##### Leadandó

- megosztható prezentációs link vagy a diák;
- a végső Figma-prototípus linkje;
- a bemutató tartalmazza:
  - a projekt témáját és a választás okát;
  - a problémát, a célfelhasználót és a fontos fájdalompontokat;
  - a kutatás, a persona és a journey legfontosabb tanulságait;
  - a megoldási irány kiválasztását és a fő tervezési döntéseket;
  - a kapott visszajelzéseket, az ezek nyomán történt változtatásokat és az eredményt a sikerkritériumhoz mérve;
  - a végső prototípust, a korlátokat és a következő lépést;
- rövid önreflexió arról, mi a legerősebb bizonyítékod, és mit vizsgálnál vagy fejlesztenél tovább;
- opcionális: a portfólióeset vázlata a leckében tanult szerkezetben.

A bemutató legyen önállóan követhető: minden állításnál derüljön ki, milyen megfigyelés, kutatás vagy tervezési döntés támasztja alá.

##### Értékelési szempontok

- A történet a problémával kezdődik, nem a végső képernyővel.
- Minden fő állításnál van bizonyíték; a kis minta korlátja ki van mondva.
- A dián egy fő állítás van; a prezentáció nem tele szöveggel.
- Az élő bemutató rövid, a kulcsdöntést bizonyítja, és van tartalék.
- A reflexió konkrét, bizonyítékhoz kötött, és következő lépéshez vezet.

---
