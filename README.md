# Aeria Advanced Display untuk OBS Studio

Plugin OBS untuk membuat **Virtual Canvas**, menyusun sumber secara berlapis, lalu memetakan hasilnya ke layer output/frame dengan *warping*, *mesh subdivision*, *frame masking*, dan projector multi-monitor. Dokumentasi ini disusun ulang dari source code aktual pada working tree `v0.4.0`, bukan dari README lama.

**Posisi singkat:** secara konsep, plugin ini mirip dengan fitur **Advanced Output** di Resolume Arena: konten disusun di satu canvas, dipotong menjadi beberapa area output, lalu dipetakan ke monitor/projector. Perbedaannya, alur ini disesuaikan penuh dengan OBS — hasil akhir tetap berupa source OBS biasa bernama `Advanced Display - <nama canvas>`, kanvas utama OBS tidak diubah, dan projector dibuka melalui API OBS.

Peta mentalnya:

- **Virtual Canvas** ≈ composition/canvas di Resolume.
- **Canvas Sources** ≈ layer/clip.
- **Frame** ≈ slice/screen layout output.
- **Input transform + crop** ≈ posisi dan ukuran layer.
- **Homography/mesh** ≈ warp/keystone.
- **ProjectorManager** ≈ pemetaan output ke monitor.

> Catatan: `buildspec.json` dan `src/plugin-macros.h` saat ini menunjukkan versi `0.4.0`; `build_and_install.ps1` membaca versi langsung dari `buildspec.json`. README lama masih menyebut `v0.0.1` dan OBS 32/33+; klaim tersebut tidak lagi dipakai di sini.

---

## Ringkasan

Aeria Advanced Display bekerja dengan cara:

1. Membuat satu atau beberapa **Virtual Canvas** dengan resolusi sendiri-sendiri.
2. Menaruh **input sources** di zona bawah canvas: Program Out, Scene, OBS Source, Canvas lain, atau TestCard.
3. Menaruh satu atau beberapa **Frame** di zona atas canvas. Setiap Frame mengambil potongan dari komposit input lalu memetakannya ke koordinat output.
4. Menampilkan hasil akhir melalui OBS Source internal bernama `Advanced Display - <nama canvas>`.
5. Membuka hasil tersebut ke monitor fullscreen atau jendela projector.

Plugin tidak mengubah resolusi kanvas utama OBS.

## Perubahan v0.3.0

Fokus: membereskan temuan T3–T9.

- **T3 (z-order)** Komposit final dan preview Canvas Input memakai urutan render yang sama: sumber paling atas pada daftar Sources tampil paling atas di Canvas Input/Output/projector.
- **T4 (grid)** `grid_points` selalu dinormalkan agar cocok dengan `subdivisionX/Y` saat config dimuat dan saat subdivision diubah, sehingga model tetap sumber kebenaran (bukan salinan snapshot render).
- **T5 (window projector)** Flag `window_projector_open` kini disimpan saat window projector dibuka/ditutup, dan OBS membukanya lagi saat startup lewat `ProjectorManager::RestoreWindowProjectors()` (dipicu `OBS_FRONTEND_EVENT_FINISHED_LOADING`).
- **T6 (lokalisasi)** Label menu, tombol, dan judul panel utama memakai `obs_module_text()` dengan kunci di `data/locale/en-US.ini`.
- **T7 (thread safety)** `config_mutex_` menjadi recursive mutex, getter pencarian (`GetCanvasById`, `GetActiveCanvas`, `GetSourceById`, `GetSelectedSource`) terkunci, ditambah `GetConfigCopy()` untuk akses lintas-thread.
- **T8 (Cancel)** Tombol Cancel menulis ulang config yang direstore ke disk, sehingga perubahan yang batal tidak ikut tersimpan.
- **T9 (build script)** `build_and_install.ps1` tidak lagi hard-coded: auto-deteksi folder OBS (menelusuri ke atas), versi dibaca dari `buildspec.json`, plus parameter `-ObsDir`, `-Version`, `-WorkspaceRoot`.

### Improvisasi (v0.3.0)

- **Frame terkunci saat Edit Point di Canvas Output** — saat tab **Canvas Output** berada di mode **Edit Point**, badan frame tidak bisa digeser dengan drag (fokus ke pengeditan titik sudut/subdivision). Di mode **Transform**, frame tetap bisa digeser; seleksi dan handle resize/rotate berfungsi di kedua mode.
- **Tombol Reset Subdivision** — tombol baru di panel **Sources Settings**, tepat di bawah **Reset Perspective**. Fungsinya mengembalikan titik-titik subdivision ke posisi default (interpolasi homografi dari corner, sama dengan render 1x1) tanpa mengubah perspective maupun jumlah subdivision; berguna untuk membatalkan pengeditan titik mesh yang keliru.

---

## Perubahan v0.3.1 — TestCard (Test Pattern Generator)

Fokus: merombak Canvas Source **TestCard** agar berfungsi seperti *Test Pattern by Ventu* (Resolume): satu generator yang otomatis menampilkan pola uji **per Frame**.

### Konsep baru
- TestCard **tidak punya ukuran sendiri** (tidak bisa digeser). Fungsinya generator.
- Saat TestCard ada & terlihat, untuk **setiap Frame** digambar checker + crosshair + lingkaran + **label** (`NAMA`, `SIZE: WxH`, `X:.. Y:..`) mengisi rect **input** Frame itu.
- Karena digambar di zona input, pola otomatis muncul di **Canvas Input**, lalu **ter-warp** di **Canvas Output/projector** (label ikut transformasi).
- Warna tiap Frame **berbeda** dan deterministik dari (seed, id Frame); menekan tombol **Auto Color** memberi warna acak baru ke semua Frame.
- **Maksimal satu TestCard per Virtual Canvas** (menu dinonaktifkan bila sudah ada). Lock = tidak terjadi apa-apa; Hide = hilang seperti sumber lain.
- TestCard mengikuti **urutan layer** Sources (bukan dipaksa paling atas).

### Perbaikan bug
- **Canvas Input blank** — `RenderCanvasInputPreview` sekarang juga merender TestCard (sebelumnya `RenderInputSourceLayer` melewati tipe TestCard).

### Properti (halaman TestCard)
- **Auto Color** — tombol: sekali klik → warna acak baru untuk semua Frame.
- **2nd Color (kecerahan)** — slider 10–90.
- **Pola Uji** — checkbox Checker / Crosshair / Lingkaran Tengah + ukuran kotak checker (px canvas; default 64 → kotak lebih banyak).
- **Label Info** — checkbox tampilkan label + slider skala.
- Skema lama (`auto_color`, `color1/color2`, `cabinet_w/h`) dibuang; config lama tetap dibaca (kompatibel lewat `cabinet_w` → `cabinet_size`).

### Penyempurnaan (v0.3.1)
- **Urutan layer dihormati** — TestCard mengikuti posisinya di daftar Sources; sumber (mis. Program Out) yang berada di atasnya tetap tampil menutupi pola.
- **Lingkaran tengah inscribed** — radius = ½ sisi terpendek, sehingga lingkaran menyentuh tepi Frame.
- **Motion Test (gradient sweep)** — band gradient putih tipis yang melintas diagonal dari kiri-atas ke kanan-bawah; sekali sapuan 5 detik, jeda 2 detik, lalu berulang. Bisa **Whole canvas** atau **Per frame**. Kemiringan band mengikuti **aspek rasio** Frame/Canvas, lebar dinaikkan, dan profilnya **sawtooth** (0% → 100% lalu terpotong tajam) agar tepi layaknya garis.
- **Virtual Canvas sebagai sumber** — menu **Virtual Canvas** di Add source; memilih canvas lain sebagai input (pengaturan seperti Program Out/Scene, plus pilihan **Canvas Feed**: `Canvas Input` (default) atau `Canvas Output`).
- **UI full Bahasa Inggris** (label, tooltip, judul dialog).
- Teks kredit di bawah editor: teks putih tipis **bisa diklik** (membuka github.com/aeriacreative).

---

## Perubahan v0.4.0 — Undo/redo menyeluruh & drag daftar dihapus

Fokus: membuat mekanisme undo/redo mencatat setiap perubahan state dan menghapus drag & drop daftar yang belum andal.

- **Drag & drop daftar dihapus**: **Virtual Canvas**, zona Frame/MSK, dan zona input **Canvas Sources** kembali menjadi daftar biasa tanpa drag. Pengurutan tetap lewat tombol **Up/Down** di bawah daftar dan menu **Order → Move Up/Move Down**.
- **Undo/redo diperbaiki**: langkah undo tidak lagi melompati satu snapshot, sehingga satu undo hanya membatalkan satu perubahan (bukan dua perubahan sekaligus). Redo mengembalikan state dengan benar.
- **Semua perubahan transform input dicatat**: posisi, ukuran, crop, rotation, flip, dan masking lewat spinbox/tombol kini masuk undo. Edit beruntun pada kontrol yang sama digabung menjadi satu entri.
- **Perubahan output dicatat**: corner pin, posisi/ukuran/scale/rotation output, flip output, dan Reset Perspective kini masuk undo.
- **Subdivision & mesh tercatat**: perubahan subdivision X/Y, Reset Subdivision, serta geser titik mesh/corner di viewport masing-masing menjadi langkah undo sendiri.
- **Masking tercatat**: perubahan shape/feather/invert, masking Frame, geser titik mask, tambah titik (klik dua kali), hapus titik (klik kanan), dan Reset Mask kini masuk undo.
- **TestCard & Canvas Feed tercatat**: perubahan properti TestCard dan pilihan Canvas Feed kini bisa di-undo.
- **Preview tidak melompat setelah undo**: zoom/pan dipertahankan dan langsung disinkronkan setelah undo/redo, jadi preview tidak lagi pindah ke pojok sampai digeser.

---

## Perubahan v0.3.9 — Drag & drop daftar selalu bisa diulang

Fokus: membereskan temuan lanjutan setelah uji v0.3.8 (drag hanya berhasil sekali atau kadang tidak jalan).

- **Drag dimulai manual dari `mouseMoveEvent`**: daftar tidak lagi bergantung pada state internal `QAbstractItemView` (`pressedIndex`, `currentRow`, `DraggingState`) saat memulai drag. Setiap gerakan mouse dengan tombol kiri di atas baris memulai drag baru, jadi drag kedua dan seterusnya tetap berjalan.
- **Identitas baris disimpan saat drag dimulai**: reorder memakai source/canvas id yang ditangkap di awal drag, bukan `currentRow()` yang bisa berubah setelah daftar dibangun ulang.
- **Daftar tidak dibangun ulang saat drag berjalan**: perubahan dari model selama drag ditunda dan diproses setelah drag selesai, sehingga baris yang sedang di-drag tidak terhapus di tengah operasi dan drop selalu diterima.
- **State view dibersihkan setelah drop** (`stopAutoScroll`, `NoState`, repaint), sehingga drag berikutnya dimulai dari kondisi bersih.
- Berlaku untuk **Virtual Canvas**, zona Frame/MSK, dan zona input **Canvas Sources**.

---

## Perubahan v0.3.8 — Perbaikan drag & drop dan titik mask

Fokus: membereskan dua temuan setelah uji v0.3.7.

- **Drag & drop tidak lagi menghilangkan item**: `startDrag()` kini dijalankan manual tanpa `clearOrRemove()`, sehingga baris yang di-drag tidak ikut terhapus dari daftar **Virtual Canvas** maupun **Canvas Sources**. Pengurutan model dijalankan setelah drag selesai (putaran event berikutnya), jadi daftar tidak dibangun ulang di tengah proses drop dan drag berikutnya tetap berfungsi.
- **Titik mask bebas keluar dari kotak transform**: batas `[0,1]` pada titik polygon Output Masking dihapus. Sudut dan titik tambahan (Rectangle) bisa digeser melewati tepi quad transform, termasuk ke luar kotak, dan titik baru hasil klik dua kali di tepi juga tidak lagi dipaksa masuk ke dalam kotak. Render memakai homografi yang sama sehingga bentuk di luar quad tetap terpetakan dengan benar.

---

## Perubahan v0.3.7 — Penomoran MSK, edit titik, dan drag & drop

Fokus: menyempurnakan Output Masking dan pengurutan daftar, serta memperbaiki geometri subdivision.

- **Label disederhanakan**: menu dan judul panel menjadi **Output Masking** (tanpa akhiran `(MSK)`).
- **Freeform dihapus**: pilihan bentuk kini hanya **Rectangle** dan **Circle**. Rectangle memakai model polygon penuh, jadi kebutuhan bentuk bebas tetap terpenuhi.
- **Penomoran mask berurutan per bentuk**: mask baru, duplikat, dan paste selalu dinamai `Mask Rect 1`, `Mask Rect 2`, … atau `Mask Circle 1`, `Mask Circle 2`, … (tidak pernah `Mask Rect Copy`).
- **MSK selalu bisa dipilih**: klik di dekat tepi mask tetap memilih mask walau posisinya berada di bawah Frame. Interior mask tidak memblokir pemilihan Frame.
- **Titik polygon bebas**: di mode Edit Point, klik dua kali di dekat garis tepi mask menambah titik baru (untuk Rectangle), dan titik tersebut bebas digeser ke mana saja. Seleksi multi-titik memakai Shift/Ctrl.
- **Hapus titik lewat klik kanan**: klik kanan pada satu titik (atau pada seleksi multi-titik) menampilkan aksi **Delete Point** / **Delete N Points**. Titik minimum yang tersisa adalah 3.
- **Drag & drop daftar**: **Virtual Canvas** dan kedua daftar **Canvas Sources** (zona Frame/MSK dan zona input) bisa diurutkan dengan drag & drop seperti daftar standar OBS. Urutan tetap dijaga per zona.
- **Subdivision tidak lagi menggeser/melonjongkan preview**: titik kontrol mesh dihitung dengan homografi yang sama dengan render 1x1, dan grid lama hasil interpolasi bilinear dimigrasikan otomatis saat config dimuat. Layar uji lingkaran tetap bulat setelah subdivision diaktifkan.

---

## Perubahan v0.3.6 — Penyempurnaan MSK

Fokus: merapikan penempatan dan pengeditan Output Masking (MSK).

- **MSK pindah ke zona atas**: source Output Masking kini tampil di daftar **Canvas Sources** bersama **Frame** (zona atas), bukan lagi bercampur dengan source input di zona bawah.
- **Pen Tool diganti nama menjadi Freeform**: label submenu dan pilihan Shape memakai **Freeform**, dengan nama source default `Mask Freeform`.
- **Panel lebih ringkas**: properti yang tidak dipakai MSK (Subdivision X/Y, Reset Subdivision, dan Flip output) disembunyikan. Yang tampil hanya shape, feather, invert, corner, dan transform quad.
- **Tambah titik Freeform dengan klik dua kali**: pada mode Edit Point, klik dua kali di dekat garis polygon untuk menyisipkan titik baru di sisi tersebut (maksimal 64 titik). Titik baru tercatat sebagai undo `Add Mask Point`.

---

## Perubahan v0.3.5 — Output Masking (MSK)

Fokus: **masking output-only** dengan bentuk bebas, tanpa mengganggu Canvas Input.

- **Sumber baru `Output Masking (MSK)`** di panel Sources (submenu *Output Masking (MSK)*): **Rectangle**, **Circle**, dan **Freeform**. Source ini hanya memotong **Canvas Output**; di **Canvas Input** tidak muncul sama sekali. Di daftar Sources, MSK tampil di **zona atas bersama Frame** (bukan di zona input).
- **Bentuk & transform**: bentuk didefinisikan di ruang lokal `[0,1]²` lalu dipetakan lewat quad Output milik source, sehingga mendukung **Transform** (pindah/scale/rotate) dan **Edit Point** (tarik corner Rectangle/Circle atau titik Freeform satu per satu).
- **Freeform fleksibel**: pada mode Edit Point, **klik dua kali di dekat garis** polygon untuk menambah titik baru di sisi tersebut (maksimal 64 titik), lalu titik itu bisa langsung digeser.
- **Invert** dan **Feather** per mask. Feather dihitung dalam piksel Canvas Output lalu dikonversi ke satuan lokal, jadi tetap konsisten saat mask di-scale.
- **Beberapa mask digabung dengan irisan** (perkalian coverage): area yang bertumpuk tetap terpotong selama salah satu mask menutupinya. Mask baru otomatis diberi margin 10% agar efeknya langsung terlihat.
- **Panel mask ringkas**: properti yang tidak dipakai MSK (Subdivision X/Y, Reset Subdivision, dan Flip output) disembunyikan; yang tersisa hanya shape, feather, invert, corner, dan transform quad.
- **Undo per langkah**: perubahan shape/feather/invert, penambahan titik (`Add Mask Point`), dan drag titik mask (`Move Mask Point`) masing-masing tercatat, sehingga satu undo tidak menghapus seluruh masking.
- Mask disimpan melalui serializer (`output_mask`), ikut Export/Import Config.
- **Feather Frame kini per sisi**: feather hanya melunak pada sisi yang benar-benar ter-mask. Garis putus-putus hijau juga hanya digambar pada sisi yang ter-mask.

---

## Perubahan v0.3.4 — Penyempurnaan Frame Masking

Fokus: memperbaiki pengalaman pengeditan masking tanpa mengubah format data.

- **Undo/redo untuk masking**: setiap perubahan field mask dan `Alt + drag` kini dicatat sebagai entri undo `Mask Frame`. Edit beruntun (mengetik angka atau menggeser slider) digabung menjadi satu entri per *burst* (±600 ms), sehingga undo tidak lagi menghapus seluruh masking sekaligus.
- **Preview masking di Canvas Input**: area Frame yang terpotong mask kini ikut digelapkan di tab **Canvas Input** (mengikuti inset, feather, dan invert), bukan hanya di Canvas Output. Ini memudahkan penyesuaian tanpa berpindah tab.
- **Slider Feather**: selain kolom angka, `Feather` kini punya slider 0–500 px yang selalu sinkron dengan spinbox untuk pengaturan cepat.

---

## Perubahan v0.3.3 — Frame Masking

Fokus: **masking per-Frame** yang menyatu dengan Frame dan ikut ter-warp ke Canvas Output.

- **Field baru di halaman Input Frame**: `Mask Left`, `Mask Top`, `Mask Right`, `Mask Bottom`, `Feather`, dan `Invert Mask`. Nilai inset dalam piksel ruang Canvas Input; `Reset Mask` mengembalikan semuanya ke 0.
- **Mask dihitung langsung di shader warp** (`homography_warp.effect` dan `mesh_warp.effect`) memakai uniform `mask_rect`, `mask_feather`, dan `mask_invert` pada ruang UV Canvas Input. Karena itu output selalu mengikuti mask, rotasi, flip, dan subdivision Frame tanpa tekstur tambahan.
- **Feather** membuat tepi mask melunak (gradient alpha selebar nilai Feather); **Invert Mask** membalik area transparan/terlihat di dalam Frame.
- **Interaksi Alt + drag** pada handle tepi Frame mengatur masking seperti crop: kotak merah seleksi tetap di ukuran asli Frame, sedangkan garis hijau putus-putus bergerak ke dalam sebagai penanda batas mask. Label undo menjadi `Mask Frame`.
- Mask disimpan per Frame melalui serializer (`input.mask_*`), sehingga ikut Export/Import Config.
- Masking hanya tersedia untuk tipe **Frame**; tipe sumber lain memakai crop biasa.

---

## Perubahan v0.3.2 — Perbaikan Virtual Canvas (Canvas Output)

- **Feed `Canvas Output` tidak lagi blank.** Sebelumnya feed output dirender lewat obs source canvas internal; bila canvas sumber tidak berada di scene, hasilnya kosong. Sekarang composite output (input + frame yang sudah di-warp) dirender langsung ke tekstur milik plugin (`RenderCanvasOutputFeedTexture`) lalu ditempel ke rect sumber. Feed `Canvas Input` tetap seperti sebelumnya.
- **Crop / rotation / flip konsisten** untuk kedua feed lewat `DrawCanvasFeedTexture` (UV crop dihitung dari ukuran tekstur feed).
- Proteksi rekursi tetap berlaku (canvas yang sedang dirender tidak bisa mereferensikan dirinya sendiri, kedalaman render dibatasi).
- Ukuran default sumber Virtual Canvas tetap mengikuti ukuran canvas sumber dan diletakkan di tengah canvas pemilik.

---

## Perubahan v0.2.9

- `DisplayModel::LoadFromConfig` tidak lagi mengakses `canvases[0]` saat config/import tidak memiliki canvas.
- `ProjectorManager` sekarang menutup jendela projector OBS yang dilacak plugin saat Stop, termasuk fullscreen dan windowed projector.
- Crop pada Program Out, Scene, dan OBS Source kini tampil benar di **Canvas Input**. Scissor viewport tidak lagi memotong render tekstur crop di ruang offscreen.
- State projector ikut dibersihkan bila pengguna menutup jendela projector secara manual.

---

## Fitur yang benar-benar ada di kode

### Virtual Canvas

- Dibuat/dihapus/diduplikasi/di-copy-paste dari panel **Virtual Canvas**.
- Resolusi default `1920x1080`.
- Preset ukuran: `1920x1080`, `1280x720`, `2560x1440`, `3840x2160`, `3840x1080`, `5760x1080`, dan `Custom...` dengan rentang `100`–`16384` px.
- Monitor projector disimpan per canvas: `-1` berarti None, `0` berarti Monitor 1, dan seterusnya.
- Flag `window_projector_open` diserialisasi dan sudah dipakai untuk restore otomatis window projector saat startup.

### Model sumber berlapis

Tipe sumber yang terdaftar di `SourceType`:

| Nilai | Tipe | Zona | Keterangan |
|---:|---|---|---|
| `0` | `Frame` | Atas | Potongan output/mapping |
| `1` | `ProgramOut` | Bawah | Program output OBS; fallback ke scene aktif |
| `2` | `Scene` | Bawah | Scene OBS berdasarkan nama |
| `3` | `Canvas` | Bawah | Virtual Canvas lain (feed Input/Output, v0.3.1) |
| `4` | `ObsSource` | Bawah | Source OBS berdasarkan nama |
| `5` | `TestCard` | Bawah | Test pattern generator per-Frame (v0.3.1) |
| `6` | `OutputMask` | Atas (bersama Frame) | Output Masking: Rectangle/Circle, hanya Canvas Output (v0.3.5+) |

Menu **+** pada *Canvas Sources* menyediakan Frame, TestCard, Program Out, submenu **Virtual Canvas** (canvas lain; pilih feed **Canvas Input**/`Canvas Output` di Sources Settings), submenu Scene, submenu Source, dan submenu **Output Masking (MSK)**. Source internal `aeria_advanceddisplay_canvas_source` sengaja disembunyikan dari submenu Source untuk mengurangi risiko recursive loop.

Setiap sumber memiliki:

- **Input transform**: `x`, `y`, `width`, `height`, `crop_left/top/right/bottom`, `rotation`, `flip_h`, `flip_v`, `opacity`; khusus Frame juga `mask_left/top/right/bottom`, `mask_invert`, dan `mask_feather` (v0.3.3+).
- **Output transform** (terutama untuk Frame): `edit_mode`, `pos_x/y`, `width/height`, `scale_x/y`, `rotation`, `flip_h/v`, 4 corner point, `subdivisionX/Y`, dan `grid_points`.
- **Output Masking** (`OutputMask`): `shape` (Rectangle/Circle), `invert`, `feather` (piksel Canvas Output), dan `points` (koordinat lokal 0..1 untuk polygon Rectangle).
- Status `visible` dan `locked`.

### Tab Canvas Input dan Canvas Output

- **Canvas Input**: menampilkan komposit sumber; frame ditampilkan sebagai area potongan. Handle distribusi, rotasi, crop (non-Frame), masking Alt+drag (Frame), dan snapping tersedia di viewport. Area yang terpotong mask Frame ikut digelapkan sebagai preview.
- **Canvas Output**: menampilkan hasil pemetaan frame.
  - **Edit Point**: menarik 4 titik sudut atau titik grid. Untuk **Output Masking**, titik yang bisa ditarik adalah titik polygon Rectangle (termasuk titik tambahan) atau corner quad Circle; klik dua kali di dekat garis Rectangle menambah titik baru.
  - **Transform**: bounding box untuk posisi, skala, dan rotasi output. Selection box MSK mengikuti bentuk mask (bukan selalu kotak), dan mask hanya bisa dipilih bila tidak ada Frame di bawah kursor.
  - **Output Masking**: bentuk MSK mengalikan alpha hasil komposit Canvas Output (irisan bila lebih dari satu mask); Canvas Input tidak terpengaruh.

Subdivision X/Y dapat diatur `1`–`32`. Nilai `> 1` memakai mesh; nilai `1` memakai homografi 4 titik.

### Homografi dan mesh

- Untuk `subdivisionX == 1 && subdivisionY == 1`, plugin menyelesaikan matriks homografi `3x3` dari 4 titik sudut, lalu menginversnya. Shader `homography_warp.effect` memetakan tiap piksel output kembali ke UV input.
- Untuk subdivision lebih besar, `mesh_warp.effect` menggambar grid dari `grid_points`. Tiap sel grid dipecah lagi menjadi `6x6` mikro-segment agar tekukan lebih halus.
- Shader juga punya versi inline di `canvas-source-obs.cpp` sebagai fallback bila file `.effect` gagal dikompilasi.

### TestCard

TestCard menggambar:

- pola checker dengan warna primer/sekunder,
- 12 warna otomatis berdasarkan urutan TestCard dalam canvas,
- preset ukuran kabinet `80`, `104`, `128`, `192` px atau custom,
- diagonal crosshair,
- lingkaran tengah,
- label nama, ukuran, dan posisi XY.

### Projector

- **Start Output Projector** memanggil `obs_frontend_open_projector("Source", monitor, nullptr, namaSource)`.
- **Start Window Projector** memakai monitor `-1`.
- Ganti monitor saat projector aktif akan menutup projector lama lalu membuka projector baru.
- Menu Tools:
  - `Advanced Display` — membuka editor,
  - `Start Advanced Display` — membuka semua projector fullscreen yang monitornya `>= 0`,
  - `Stop Advanced Display` — menutup semua projector yang dilacak plugin.

> Sejak `v0.2.9`, `ProjectorManager` menyimpan pointer ke jendela projector OBS yang dibuka plugin dan memanggil `close()` saat Stop. Jika pengguna menutup projector secara manual, state internal ikut dibersihkan lewat sinyal `destroyed`.

### Shortcut editor

| Shortcut | Fungsi |
|---|---|
| `Ctrl+Z` / `Ctrl+Y`, `Ctrl+Shift+Z` | Undo / Redo |
| `Ctrl+C`, `Ctrl+V`, `Ctrl+D` | Copy, Paste, Duplicate source |
| `Ctrl+R` | Reset transform |
| `Ctrl+F` | Fit to screen |
| `Ctrl+E` | Center in canvas |
| `Delete` / `Backspace` | Hapus seleksi |
| Arrow keys | Geser 1 px |
| `Shift` + arrow | Geser 10 px |
| `Space` + drag / tombol Hand | Pan canvas |
| `Esc` | Batalkan drag / clear selection |
| `Ctrl` saat drag | Nonaktifkan snapping sementara |

---

## Arsitektur singkat

```text
OBS frontend
   |
   +-- plugin-main.cpp ---------------- lifecycle, menu Tools, config.json
          |
          +-- DisplayModel (singleton) - source of truth + undo/redo + signals
          |       |
          |       +-- DisplaySerializer - JSON <-> structs
          |
          +-- CanvasSourceObs ---------- OBS source "aeria_advanceddisplay_canvas_source"
          |       |
          |       +-- RenderCanvasWithTexRender()
          |       +-- HomographySolver / mesh shader / TestCard
          |       +-- cycle guards + showing/active refcount
          |
          +-- ProjectorManager --------- buka projector dari source canvas
          +-- VideoFeedCapture --------- refcount source untuk preview editor

Qt editor (AdvancedDisplayWindow)
   |
   +-- CanvasListWidget / SourcesListWidget
   +-- CanvasSettingsPanel / SourcesSettingsPanel
   +-- InteractiveViewport ------------ obs_display + GPU overlay, bukan CPU readback
```

### File penting

| Area | File |
|---|---|
| Entry point | `src/plugin-main.cpp` |
| Tipe data | `src/core/display-types.hpp` |
| Model & CRUD | `src/core/display-model.hpp/.cpp` |
| Serializer | `src/core/display-serializer.hpp/.cpp` |
| Render OBS source | `src/render/canvas-source-obs.hpp/.cpp` |
| Matematika homografi | `src/render/homography-solver.hpp/.cpp` |
| Projector | `src/render/projector-manager.hpp/.cpp` |
| Refcount preview | `src/render/video-feed-capture.hpp/.cpp` |
| Jendela editor | `src/frontend/advanced-display-window.cpp` |
| Viewport interaktif | `src/frontend/interactive-viewport.cpp` |
| Panel-list UI | `src/frontend/canvas-list-widget.cpp`, `sources-list-widget.cpp` |
| Panel settings | `src/frontend/canvas-settings-panel.cpp`, `sources-settings-panel.cpp` |
| Tema/gaya | `src/frontend/style-constants.hpp` |
| Shader | `data/shaders/*.effect` |
| Locale | `data/locale/en-US.ini` |

---

## Alur penggunaan

1. Buka **Tools > Advanced Display**.
2. Klik **+** pada *Virtual Canvas* untuk membuat canvas. Jika belum ada canvas, viewport menampilkan pesan `No Virtual Canvas — Click '+' to create one`.
3. Atur resolusi di panel **Canvas Settings**.
4. Klik **+** pada *Canvas Sources*:
   - tambahkan Program Out / Scene / Source sebagai input;
   - tambahkan Frame sebagai zona potongan output.
5. Di tab **Canvas Input**, atur posisi, ukuran, rotasi, crop, dan flip sumber. Area Frame menentukan bagian mana dari komposit yang dipetakan.
6. Di tab **Canvas Output**:
   - pilih **Edit Point** untuk menarik sudut/titik grid;
   - pilih **Transform** untuk mengubah bounding box frame;
   - naikkan `Sub X`/`Sub Y` untuk mapping melengkung.
7. Pilih monitor pada **Output Projector**, lalu klik **Start Output Projector** atau **Start Window Projector**.
8. Klik **Save & Close**. Config ditulis ke file plugin.
9. Untuk show berikutnya, pakai **Tools > Start Advanced Display**.

Perilaku tambahan:

- **Cancel** mengembalikan model dari snapshot JSON yang diambil saat editor dibuka.
- **Save & Close**, `closeEvent`, `hideEvent`, scene-collection cleanup, exit, dan unload melepaskan refcount preview editor.
- Perubahan tema OBS memicu repolish widget dan refresh warna overlay viewport.

---

## Build dari source

### Kebutuhan sesuai `buildspec.json`

- Windows x64
- CMake `3.28...3.30`
- C++20
- OBS sources `31.1.1`
- Prebuilt obs-deps `2025-07-11`
- Qt6 `2025-07-11` dengan komponen `Core`, `Widgets`, `Gui`
- `libobs` dan `obs-frontend-api`

`CMakeLists.txt` mengaktifkan `ENABLE_FRONTEND_API`, `ENABLE_QT`, `AUTOMOC`, `AUTOUIC`, dan `AUTORCC`.

### Build otomatis

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\build_and_install.ps1
```

Skrip melakukan:

1. `cmake --preset windows-x64`
2. `cmake --build --preset windows-x64 --config RelWithDebInfo`
3. Install ke OBS portable yang terdeteksi
4. Buat dua ZIP di `dist/`

Versi ZIP yang dihasilkan working tree ini:

- `aeria-advanceddisplay-v0.4.0-windows-x64.zip`
- `aeria-advanceddisplay-v0.4.0-programdata-x64.zip`

### Path instalasi

Layout modern/OBS 33+:

```text
<obs-root>\plugins\aeria-advanceddisplay\aeria-advanceddisplay.dll
<obs-root>\plugins\aeria-advanceddisplay\data\locale\
<obs-root>\plugins\aeria-advanceddisplay\data\shaders\
```

Skrip juga mencerminkan data ke:

```text
<obs-root>\data\obs-plugins\aeria-advanceddisplay\
```

Layout legacy:

```text
<obs-root>\obs-plugins\64bit\aeria-advanceddisplay.dll
<obs-root>\data\obs-plugins\aeria-advanceddisplay\
```

> `build_and_install.ps1` masih mengasumsikan workspace `D:\PROJECT\AERIA CREATIVE\OBS PLUGIN BY AERIA CREATIVE` dan folder portable `OBS-Studio-33.0.1-Windows-x64`, dengan fallback ke folder `OBS-Studio-*-Windows-x64` terbaru. Sesuaikan bila dipakai di mesin lain.

---

## Konfigurasi

File config berada di path yang diberikan `obs_module_config_path("config.json")` dan ditulis memakai `obs_data_save_json_safe(..., "tmp", "bak")`.

Ringkasan schema:

```jsonc
{
  "active_canvas_id": "canvas_1",
  "snapping_enabled": true,
  "snap_distance": 10.0,
  "canvases": [
    {
      "id": "canvas_1",
      "name": "Canvas Utama",
      "width": 1920,
      "height": 1080,
      "projector_monitor": -1,
      "window_projector_open": false,
      "sources": [
        {
          "id": "source_1",
          "name": "Program Out",
          "type": 1,
          "target_name": "",
          "visible": true,
          "locked": false,
          "input": {
            "x": 0, "y": 0, "width": 1920, "height": 1080,
            "crop_left": 0, "crop_top": 0,
            "crop_right": 0, "crop_bottom": 0,
            "rotation": 0, "flip_h": false, "flip_v": false,
            "opacity": 1.0
          },
          "testcard": {
            "auto_color": true,
            "color1": 4278258832,
            "color2": 4278249504,
            "cabinet_w": 128,
            "cabinet_h": 128,
            "cabinet_custom": false,
            "show_label": true,
            "label_scale": 1.0
          },
          "output": {
            "edit_mode": 1,
            "pos_x": 0, "pos_y": 0,
            "width": 1920, "height": 1080,
            "scale_x": 1, "scale_y": 1,
            "rotation": 0, "flip_h": false, "flip_v": false,
            "subdivision_x": 1, "subdivision_y": 1,
            "subdivision": 1,
            "corners": [
              { "x": 0, "y": 0 },
              { "x": 1920, "y": 0 },
              { "x": 1920, "y": 1080 },
              { "x": 0, "y": 1080 }
            ],
            "grid_points": []
          }
        }
      ]
    }
  ]
}
```

Catatan schema:

- `testcard` hanya ditulis/dibaca untuk source bertipe `5`.
- `subdivision` adalah field legacy untuk kompatibilitas; render memakai `subdivision_x` dan `subdivision_y`.
- `grid_points` berisi `(subdivision_x + 1) * (subdivision_y + 1)` titik.
- Jika `canvases` kosong, serializer mengembalikan config default dengan `canvases` kosong pula.
- `DisplayConfig::last_export_dir` ada di struct, tetapi belum diserialisasi atau dipakai UI.

---

## Render pipeline

1. `CanvasSourceVideoRender` mengambil snapshot canvas dan memasang guard siklus.
2. `RenderCanvasWithTexRender` membuat render target offscreen.
3. Zona input dirender ke tekstur komposit. Crop memakai tekstur crop sementara per kedalaman; rotasi/flip memakai matriks OBS.
4. Zona Frame mengambil UV dari `input.x/y/width/height`. Bila Frame punya masking (`HasFrameMask()`), shader warp menghitung alpha mask langsung dari `mask_rect`, `mask_feather` (per sisi: kiri/atas/kanan/bawah), dan `mask_invert`; sisi tanpa inset memakai tepi keras. Kemudian:
   - subdivision `1x1` → inverse homography + `homography_warp.effect`;
   - subdivision `>1` → grid mesh + `mesh_warp.effect`;
   - tidak ada Frame → komposit langsung digambar penuh.
4b. **Output Masking (MSK)**: bila ada source `OutputMask` yang terlihat, hasil komposit zona Frame dirender dulu ke texrender sementara, lalu mask coverage (putih × alpha per mask, dengan blend `ZERO/SRCALPHA`) dibangun di texrender lain. `output_mask.effect` mengalikan `image` dengan `mask.r` pada pass `Composite`, sehingga area di luar bentuk mask menjadi transparan. Hanya jalur **Canvas Output** (`CanvasSourceVideoRender`, `RenderCanvasOutputFeedTexture`, `RenderCanvasOutputPreview`) yang memanggil `RenderCanvasWithTexRender(..., applyOutputMask=true)`; `RenderCanvasInputPreview` tetap bersih.
5. `InteractiveViewport` menampilkan:
   - tab Input: komponen input langsung dengan scissor ke batas canvas;
   - tab Output: pipeline lengkap lewat tekstur preview;
   - overlay UI: border, selection box, handle, pin, grid, snap guide, marquee, dan label, semuanya digambar lewat `obs_display` pada graphics thread.

Pengaman recursive render:

- `kMaxRenderDepth = 8`
- thread-local set untuk canvas ID, OBS source, texrender, dan context
- `DoesObsSourceContainBlockedCanvas` melakukan traversal untuk mendeteksi siklus
- peringatan siklus hanya dicatat sekali per pasangan owner/target

---

## Lokalisasi

`OBS_MODULE_USE_DEFAULT_LOCALE(PLUGIN_NAME, "en-US")` dideklarasikan dan `data/locale/en-US.ini` berisi string menu/judul. Namun belum ada pemanggilan `obs_module_text()` di source. Sebagian besar label UI masih hard-coded di C++, termasuk string campuran Inggris dan Indonesia pada panel TestCard.

---

## Keterbatasan yang sudah teridentifikasi

- Stop projector hanya menutup jendela projector yang dibuka/dilacak plugin; projector yang dibuka manual langsung dari OBS tidak diklaim.
- TestCard berfungsi sebagai generator per-Frame (v0.3.1): menggambar pola di rect input tiap Frame; frame yang rect input-nya overlap akan saling menimpa pola.
- Config tanpa canvas aman: `active_canvas_id` dikosongkan dan tidak ada akses `canvases[0]`.
- Urutan z input konsisten antara komposit final dan preview Canvas Input (sumber paling atas pada daftar tampil paling atas).
- `window_projector_open` disimpan saat dibuka/ditutup dan di-restore saat startup melalui `RestoreWindowProjectors`.
- Build script sudah portabel (auto-deteksi OBS + versi dari `buildspec.json`).
- Lokalisasi mencakup label menu/tombol/panel utama; sebagian label panel lain masih hard-coded.
- Model memakai recursive mutex dan getter pencarian yang terkunci; getter yang mengembalikan pointer mentah masih menyisakan pemakaian tanpa lock setelah pemanggilan (perbaikan penuh perlu redesign akses model).

Analisis teknis lengkap dan titik intervensi ada di `Agent.md`.

---

## Kredit

- Author: **Aeria Creative**
- Repository: [github.com/aeriacreative](https://github.com/aeriacreative)
- Website: [linktr.ee/aeriacreative](https://linktr.ee/aeriacreative)
