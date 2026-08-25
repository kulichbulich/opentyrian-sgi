# Přechod na Git: analýza a návrh architektury

Rozbor otázky, jak dostat projekt `opentyrian-sgi` pod správu verzí, jak v něm
udržovat upravenou SDL2, a proč navrhovaná varianta „submodul + patche
generované před buildem" není nejlepší dostupná.

Dokument popisuje **návrh, nikoli stav** — v době psaní není nic z toho
realizováno.

---

## 1. Výchozí stav

Ověřeno na disku:

| co | kde | velikost | správa verzí |
| --- | --- | --- | --- |
| projekt | `Game/opentyrian-sgi/` | — | **žádná** |
| SDL2 pro IRIX | `Library/sdl2-irix/` (sourozenec) | 74 MB | **žádná** (`.git` chybí) |
| zdrojáky hry | `opentyrian2000-master/` | 22 MB | žádná (rozbalený „-master" archiv) |
| data hry | `data/tyrian2000/` | 11 MB | žádná |
| toolchain | `SGI_GCC/` (sourozenec) | — | mimo projekt |

`Library/sdl2-irix` je upravená kopie
`https://codeberg.org/IRIXNet-Development/sdl2-irix.git` — což samo o sobě není
původní SDL, ale port SDL 2.0.14 na IRIX (autor portu Axatax, verze 2.0.9;
IRIXNet posunul na 2.0.14, deklarovaným cílem je 2.0.24 nebo novější).

**Nikdo jiný v `SGI/` tenhle strom nepoužívá.** Ověřeno grepem přes celý
`SGI/` — na `sdl2-irix` odkazují čtyři soubory, všechny uvnitř tohoto projektu
(`build-sdl2.sh`, `CLAUDE.md`, `PORTING.md`, `SDL-CHANGES.md`). Přesun stromu
dovnitř projektu tedy nic dalšího nerozbije.

### Jak se dnes udržují změny v SDL

Existují **dva paralelní mechanismy**, rozdělené podle pravidla z
`SDL-CHANGES.md`: obecné opravy jdou natrvalo do vendorovaného stromu,
IRIX-specifické do jednorázové pracovní kopie.

1. **Přímé editace** `Library/sdl2-irix` — šest oprav A1 až A6. Nejsou nikde
   zaznamenané jako diff, jen popsané prózou.
2. **`sed -i` v `build-sdl2.sh`** — dvě opravy aplikované na pracovní kopii
   v `build/sdl2/src/`, plus jedenáct `ac_cv_*` override pro `configure`.

Aby se dalo poznat, že skupina 1 přežila zkopírování stromu, obsahuje
`SDL-CHANGES.md` sekci E: ručně psaný seznam `grep` příkazů. Vlastní dokument
k tomu poznamenává, že dva z těch greppů jsou slabé a vyžadují lidskou kontrolu.

---

## 2. Doporučení ve zkratce

| návrh uživatele | doporučení |
| --- | --- |
| projekt do gitu | **ano** |
| SDL jako submodul | **ano** |
| generovat patche před buildem | **ne — forkni místo toho** |
| — | patche generovat *z* forku jako dokumentaci |
| — | `sed -i` z `build-sdl2.sh` zrušit, přesunout do forku |
| — | fork hostovat na GitHubu, ne na Codebergu |

Podstatou je **ubrání** jednoho kroku, ne přidání. Krok „vygeneruj a aplikuj
patche" v návrhu odpadá úplně.

---

## 3. Proč fork, a ne patche

`git rebase` **je** operace „přenes moje změny na novou upstream verzi" — ale
s 3-way merge, konfliktními značkami, `git rerere` a historií. `git apply`
a `patch` mají jen kontextové párování a při posunu kódu selhávají hůř.
Deklarovaným cílem upstreamu je rebase z 2.0.14 na 2.0.24, tedy deset minor
verzí; to je přesně situace, pro kterou je `rebase` navržený a patch soubory ne.

Tři konkrétní důvody:

### 3.1 Checklist se rozejde s realitou, diff ne

Sekce E v `SDL-CHANGES.md` je ručně udržovaný seznam greppů, který existuje
jen proto, že neexistuje diff. S forkem je tím checklistem

```sh
git diff upstream/master...irix-opentyrian
```

— vždy přesný, nikdy zastaralý, generovaný z toho, co skutečně je ve stromu.
Ručně psaný seznam se od skutečnosti postupně rozejde; diff to nedokáže.

Zbytek `SDL-CHANGES.md` **si hodnotu podrží**. Diff neřekne, že A2, A4, A5 a A6
jsou jeden řetěz a ne čtyři nezávislé opravy, ani že mezistavy selhávají
způsobem, který ukazuje na špatnou vrstvu. To je vysvětlení, ne data — a
zůstává v dokumentu.

### 3.2 Patche mají stavový problém

Když se najde další chyba v SDL, edituje se patch soubor, nebo strom? Obojí je
polovinu času špatně a rozdíl se pozná až později. S větví se prostě edituje
a commituje.

### 3.3 Submodul SHA je přesný záznam

Commit hlavního repa jednoznačně určuje, která verze SDL vyrobila kterou
binárku. To je bisektovatelné. U patchů je ten vztah jen nepřímý, přes obsah
souborů v adresáři s patchi — a ten se může s realitou rozejít.

---

## 4. Nález: `sed -i` selhává tiše

Nejostřejší jednotlivý problém současného uspořádání. `build-sdl2.sh` obsahuje:

```sh
sed -i -e 's/^            unsetenv(name);$/#if defined(HAVE_UNSETENV)\
            unsetenv(name);\
#endif/' "${WORK_SRC}/src/stdlib/SDL_getenv.c"
```

Vzor je kotvený `^` a `$` a spoléhá na přesně dvanáct mezer odsazení.

**`sed` bez nalezené shody skončí s návratovým kódem 0.** `set -e` na začátku
skriptu tohle nezachytí. Až upstream to místo přeformátuje nebo posune,
záplata se tiše neaplikuje, build proběhne bez varování a chyba se projeví až
při kompilaci — nebo hůř, projeví se až za běhu.

Je to přesně ta třída selhání, kterou `CLAUDE.md` popisuje jako
„stale-build traps": build uspěje, binárka vypadá dobře, a změna v ní prostě
není.

Ve větvi tohle nastat nemůže — rebase buď projde, nebo nahlásí konflikt. Nikdy
neuspěje tím, že by změnu zahodil.

Rozdělení „obecné vs. IRIX-specifické" se tím neztrácí, jen se zapíše do
commit messages místo do dvou různých mechanismů. Při upstreamování se
cherry-pickne jen ta obecná část.

---

## 5. Patche obrátit: výstup, ne vstup

Patche se generují **z** forku, místo aby se aplikovaly **do** buildu:

```make
sdl-patches:
	git -C external/sdl2-irix format-patch \
	    upstream/main..irix-opentyrian -o ../../patches/sdl2-irix/
```

`SDL-CHANGES.md` označuje A2, A4 a A5 za obecné chyby X11 backendu, nikoli
IRIX-specifické, a za kandidáty na odeslání upstreamu. Výstup
`git format-patch` je přesně formát, který se pro to posílá. Když platí „jeden
commit = jedna oprava, A-číslo v předmětu", mapuje se výsledek 1:1 na tabulku
v `SDL-CHANGES.md`.

**Výstup se ale necommituje** — dřívější verze tohoto dokumentu tvrdila opak
a byla vedle. Pro build ani pro rebase nejsou patche potřeba k ničemu: nic je
nečte a submodul nese změny jako commity. Zbývalo by jim jediné, co se nedá
vyrobit na požádání — přežít, kdyby fork na cizím serveru zmizel. Proti tomu
stojí, že **commitnutý generovaný artefakt tiše zestárne**: stačí jeden commit
do submodulu bez `make sdl-patches` a `patches/` začne lhát.

To je přesně ta vada, kvůli které je nedůvěryhodná sekce E v
`SDL-CHANGES.md` — ručně udržovaný seznam greppů, který se rozejde se
skutečností. Zavést ji znovu v jiné podobě by bylo pokrytecké. Lepší žádná
kopie než kopie, která nenápadně nesouhlasí se submodulem.

Adresář je proto v `.gitignore` a cíl se pouští, až když jsou soubory
opravdu potřeba.

---

## 6. Co submodulovat a co vendorovat

Pravidlo: **submoduluj to, co rebasuješ; vendoruj to, co zmrazíš.**

| strom | rozhodnutí | zdůvodnění |
| --- | --- | --- |
| `sdl2-irix` | **submodul** na vlastní fork | aktivně se sleduje upstream, čeká rebase 2.0.14 → 2.0.24 |
| `opentyrian2000-master` | **vendorovat** | nikdy se nepatchuje, vše jde přes `compat/` a `-include`; navíc rozbalený archiv bez známého commitu, takže pin na submodul nezaručí stejné bajty. Vyloučit `build/` a `obj/`. |
| SDL2\_net (z `-esp`) | **vendorovat** | jediná změněná řádka, zmražené |
| `data/tyrian2000` | commitnout | freeware, redistribuovatelné; 11 MB git zvládne bez LFS; „self-contained" je deklarovaná hodnota projektu |
| `lib/`, `build/`, `*.bin`, `*.lst` | `.gitignore` | včetně `build/deploy/`, přestože přežívá `make clean` |
| `SGI_GCC/` | mimo repo | zaznamenat verzi — je to větší díra v reprodukovatelnosti než SDL |

Vendorování zdrojáků hry není ústupek. Je to poctivější volba než submodul:
u stromu neznámého původu by pin předstíral přesnost, kterou nemá.

---

## 7. Hosting forku

Na fork tlačítkem přímo na Codebergu je potřeba účet, stejně jako na PR proti
upstreamu (Forgejo umí PR jen z forku na téže instanci).

**Fork ale nemusí být na stejném hostu jako upstream.** Remote je jen URL.
Na stroji je už nakonfigurovaný GitHub (`gh` přihlášen jako `kulichbulich`,
protokol SSH, klíč `id_ed25519`), a projekt `iris_kulich` používá přesně tenhle
vzor:

```
origin        git@github.com:kulichbulich/iris_kulich.git   # vlastní fork
techomancer   git@github.com:techomancer/iris.git           # upstream
* gdb-stepping-fixes                                        # větev s opravami
```

Pro SDL to samé, jen upstream leží na Codebergu:

```sh
git clone https://codeberg.org/IRIXNet-Development/sdl2-irix.git \
          external/sdl2-irix
cd external/sdl2-irix
git remote rename origin upstream
gh repo create kulichbulich/sdl2-irix --private --source=. --remote=origin
git checkout -b irix-opentyrian
#  ... commity A1 až A6 ...
git push -u origin irix-opentyrian
```

Poté `git fetch upstream && git rebase upstream/master` funguje stejně jako
u iris; to, že jsou remotes na různých hostech, gitu nevadí.

**Cena:** nelze otevřít PR na Codebergu. To je ale až pro upstreamování
A2/A4/A5, které `SDL-CHANGES.md` stejně podmiňuje odstraněním diagnostik ze
sekce B. Dá se odložit; až na to dojde, buď účet na Codebergu (registrace
zdarma), nebo poslat výstup `format-patch` přes issue.

---

## 8. Cílová struktura

```
opentyrian-sgi/                  # hranice git repa je tady, ne v SGI/
├── .gitignore                   # lib/ build/ patches/ *.bin *.lst
├── .gitmodules
├── external/
│   ├── sdl2-irix/               # submodul -> fork, větev irix-opentyrian
│   └── sdl2_net/                # vendorováno, zmrazeno (viz PROVENANCE.md)
├── opentyrian2000-master/src/   # vendorováno, bez build/ a obj/
├── compat/                      # beze změny
├── config/  doc/  tools/  data/ # beze změny
├── cross-env.sh                 # cesty relativní (viz níže)
├── build-sdl2.sh                # zdroj z external/, sed patche pryč
├── build-sdl2_net.sh
└── Makefile

(patches/ je gitignorovaný výstup `make sdl-patches`, ne součást repa —
viz §5)
```

Hranice repa je na úrovni projektu, ne `SGI/`. Projekt je záměrně
self-contained; `SGI_GCC` (toolchain), `iris_kulich` (vlastní git) a `Library/`
jsou samostatné věci.

`build-sdl2.sh` se mění minimálně. **Kopírování do `build/sdl2/src/` musí
zůstat** — důvod je zdokumentovaný přímo v komentáři skriptu: veřejné hlavičky
SDL2 dělají `#include "SDL_config.h"` v uvozovkách, GCC prohledává nejdřív
adresář includujícího souboru, a ve stromu je zastaralý `SDL_config.h` z nějakého
dřívějšího nativního běhu. Mění se jen zdrojová cesta (z absolutní na
`external/sdl2-irix`) a mizí oba `sed`y.

### `cross-env.sh` a absolutní cesty

```sh
export SGI_ROOT="/media/kulich/data/Emulation/SGI"
```

Tohle je první věc, která praskne na jakémkoli jiném stroji, jakmile je projekt
na gitu. `PROJECT_ROOT` odvodit z umístění skriptu, `SGI_ROOT` a `TOOL`
umožnit přebít z prostředí.

---

## 9. Plán realizace

Pořadí je zvolené tak, aby první krok nic neměnil mimo `external/`
a šel zahodit.

1. **Klon a diagnóza diffu.** Naklonovat upstream, porovnat proti lokálnímu
   `Library/sdl2-irix`, zjistit, jestli je diff čistý (viz riziko 10.1).
2. **Commity A1 až A6** na větvi `irix-opentyrian`, jeden commit na opravu,
   A-číslo v předmětu.
3. **Přidat obě `sed` opravy** jako další dva commity, označené jako
   IRIX-specifické.
4. **Push** na `kulichbulich/sdl2-irix`.
5. **`git init`** hlavního projektu, `.gitignore`, první commit.
6. **Přidat submodul** na `external/sdl2-irix`, upravit `build-sdl2.sh`
   a `cross-env.sh`.
7. **Ověřit build** všech tří stupňů a porovnat `md5sum` binárky
   s předchozí — musí sedět, protože se nemění nic ve zdrojácích.
8. **Cíl `sdl-patches`** — generuje se na požádání, výstup se necommituje
   (§5).

Krok 7 je podstatný: celá tahle změna je čistě organizační a **nesmí změnit
výslednou binárku**. Když se md5 rozejde, něco se cestou ztratilo.

---

## 10. Rizika a co ověřit

### 10.1 Neznámý výchozí commit

`Library/sdl2-irix` nemá `.git`, takže není známo, kterému upstream commitu
odpovídá. README je datované 03/12/2025. Pokud od té doby upstream cokoli
commitnul, diff „lokální strom vs. čerstvý klon" nebude obsahovat jen šest
oprav, ale i cizí upstream změny promíchané mezi ně.

**Musí se ověřit před krokem 2.** Postup: naklonovat, projít historii k datu
README, najít commit s nejmenším diffem proti lokálnímu stromu a od něj větvit.

### 10.2 Diagnostiky v sekci B

`SDL-CHANGES.md` sekce B popisuje `SDL_Log` volání zkompilovaná ve stromu, která
nejsou opravy chyb. Do commitů A1–A6 nepatří — mají jít do samostatného commitu
navrch, aby se daly snadno vynechat při upstreamování.

### 10.3 Rebase na 2.0.24 tímhle nezlevní

Fork rebase **zjednodušuje**, ale nedělá ho triviálním. A4 sahá do tří souborů
X11 backendu a A5/A6 jsou dvě různé editace téhož souboru — konflikty se dají
čekat. Rozdíl je, že o nich git řekne, místo aby je tiše zahodil.

### 10.4 Velikost repa

Zhruba 33 MB vendorovaného obsahu (zdrojáky hry bez `build/`/`obj/` plus data)
v prvním commitu. Bez LFS to je v pořádku, ale je to nevratné rozhodnutí —
odstranění z historie později znamená přepis celé historie.
