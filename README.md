# Aeria Advanced Display untuk OBS Studio

[![Version](https://img.shields.io/badge/version-0.4.0-white.svg)](https://github.com/aeriacreative/obs-aeria-advanceddisplay)
[![OBS Studio](https://img.shields.io/badge/OBS%20Studio-31%20%7C%2032%20%7C%2033%2B-green.svg)](https://obsproject.com)
[![Platform](https://img.shields.io/badge/platform-Windows%20x64-lightgrey.svg)]()
[![License: GPL v2](https://img.shields.io/badge/License-GPL%20v2-orange.svg)](LICENSE)
[![Buy Me A Coffee](https://img.shields.io/badge/Buy%20Me%20A%20Coffee-Donate-yellow.svg?logo=buy-me-a-coffee)](https://buymeacoffee.com/aeriacreative)
[![Creator](https://img.shields.io/badge/Created%20by-Aeria%20Creative-00d2ff.svg)](https://linktr.ee/aeriacreative)

**Aeria Advanced Display** adalah plugin OBS Studio untuk membangun **Virtual Canvas** berlapis, memotongnya menjadi beberapa area output (**Frame**), lalu memetakan setiap potongan ke layar/projector dengan **homography warping**, **mesh subdivision**, **frame masking**, dan **output masking**. Plugin ini ditujukan untuk live streaming, esports, podcast, instalasi, dan kebutuhan projection mapping yang biasanya menuntut software terpisah.

Alur kerjanya mirip fitur **Advanced Output** di Resolume Arena, tetapi sepenuhnya menyatu dengan OBS: hasil akhir tetap berupa source OBS biasa bernama `Advanced Display - <nama canvas>`, kanvas utama OBS tidak diubah, dan projector dibuka melalui API OBS.

Dikembangkan oleh [**Aeria Creative**](https://linktr.ee/aeriacreative).

---

<div align="center">
  <img src="assets/aeria-advanceddisplay-hero.png" alt="Aeria Advanced Display v0.4.0 di OBS Studio" width="900" />
  <p><em>Aeria Advanced Display v0.4.0 — tiga Frame dengan perspektif, mesh subdivision, dan output masking di dalam OBS Studio</em></p>
</div>

---

## Posisi Singkat

Peta mental dari istilah yang dipakai plugin:

- **Virtual Canvas** ≈ composition/canvas di Resolume.
- **Canvas Sources** ≈ layer/clip.
- **Frame** ≈ slice/screen layout output.
- **Input transform + crop** ≈ posisi dan ukuran layer.
- **Homography/mesh** ≈ warp/keystone.
- **ProjectorManager** ≈ pemetaan output ke monitor.

Plugin **tidak mengubah resolusi kanvas utama OBS**. Semua komposisi terjadi di dalam Virtual Canvas milik plugin.

---

## Fitur Utama

### Virtual Canvas & Canvas Sources
- Buat, hapus, duplikasi, dan copy-paste beberapa **Virtual Canvas** dengan resolusi masing-masing (default `1920x1080`).
- Preset ukuran: `1920x1080`, `1280x720`, `2560x1440`, `3840x2160`, `3840x1080`, `5760x1080`, dan `Custom` (`100`–`16384` px).
- Tipe sumber: **Frame**, **Program Out**, **Scene**, **Virtual Canvas lain** (feed Input/Output), **OBS Source**, **TestCard**, dan **Output Masking (MSK)**.
- Setiap sumber punya input transform (`x`, `y`, `width`, `height`, crop, rotation, flip, opacity), status **visible/locked**, serta output transform untuk Frame.
- Urutan layer konsisten: sumber paling atas pada daftar tampil paling atas di Canvas Input, Canvas Output, dan projector.

### Warping & Mesh Subdivision
- **Transform**: memindah, men-scale, dan merotasi bounding box output.
- **Edit Point**: menarik 4 titik sudut (corner pin) atau titik grid mesh.
- **Homography**: dengan subdivision `1x1`, plugin menyelesaikan matriks `3x3` dari empat corner lalu menginversnya; shader `homography_warp.effect` memetakan tiap piksel output kembali ke UV input.
- **Mesh**: subdivision `2`–`32` memakai `grid_points` dan `mesh_warp.effect`, dengan tiap sel dipecah menjadi `6x6` mikro-segment agar tekukan halus.
- **Reset Perspective** dan **Reset Subdivision** mengembalikan geometri ke kondisi default tanpa mengubah jumlah subdivision.

### Frame Masking
- Masking **per Frame** yang menyatu dengan transform: `Mask Left/Top/Right/Bottom`, `Feather`, dan `Invert Mask`.
- Dihitung langsung di shader warp, sehingga mask selalu mengikuti rotasi, flip, dan subdivision Frame.
- **Alt + drag** pada handle tepi Frame mengatur mask seperti crop.
- Preview area ter-mask ikut digelapkan di tab **Canvas Input**.

### Output Masking (MSK)
- Sumber **Output Masking** yang hanya memotong **Canvas Output**; Canvas Input tidak terpengaruh.
- Bentuk **Rectangle** dan **Circle**, dengan **Invert** dan **Feather** per mask.
- Beberapa mask digabung dengan irisan (perkalian coverage).
- Titik polygon bebas digeser, bahkan keluar dari kotak transform. Klik dua kali di dekat garis Rectangle menambah titik; klik kanan pada titik membuka **Delete Point** (minimum 3 titik).
- Penomoran otomatis per bentuk: `Mask Rect 1`, `Mask Rect 2`, `Mask Circle 1`, dan seterusnya.

### TestCard (Test Pattern Generator)
- Generator pola uji **per Frame**: checker, crosshair, lingkaran tengah, dan label (`NAMA`, `SIZE`, `X/Y`).
- Warna tiap Frame deterministik dari `(seed, id Frame)`; tombol **Auto Color** memberi warna acak baru.
- Pola mengikuti urutan layer Sources dan ikut ter-warp di Canvas Output/projector.
- **Motion Test**: band gradient putih yang melintas diagonal, bisa untuk seluruh canvas atau per Frame.

### Projector
- **Start Output Projector** membuka projector fullscreen pada monitor yang dipilih per canvas.
- **Start Window Projector** membuka projector dalam jendela.
- Ganti monitor saat projector aktif akan menutup projector lama dan membuka yang baru.
- Flag `window_projector_open` disimpan dan dipulihkan otomatis saat OBS startup.
- Menu **Tools**:
  - **Advanced Display** — membuka editor.
  - **Start Advanced Display** — membuka semua projector fullscreen yang monitornya `>= 0`.
  - **Stop Advanced Display** — menutup semua projector yang dilacak plugin.

### Undo / Redo Menyeluruh (v0.4.0)
- Setiap perubahan state tercatat: transform input, crop, rotation, flip, opacity, frame masking, output transform, corner pin, subdivision, mesh point, output masking, TestCard, Canvas Feed, ukuran canvas, dan projector.
- Edit beruntun pada kontrol yang sama (mengetik angka atau menggeser slider) digabung menjadi satu entri agar history tidak banjir.
- Satu langkah undo hanya membatalkan satu perubahan — tidak lagi melompati satu snapshot.
- Zoom/pan preview dipertahankan dan langsung disinkronkan setelah undo/redo.

### UI / UX
- Editor Qt6 yang mengikuti tema OBS aktif.
- Drag & drop daftar dihapus pada v0.4.0; pengurutan memakai tombol **Up/Down** dan menu **Order → Move Up/Move Down**.
- Panel **Canvas Settings**, **Sources Settings**, **Export/Import Config**, dan **Save & Close**.
- Shortcut lengkap untuk undo/redo, copy/paste, reset, fit, center, dan nudge.

---

## Instalasi

Unduh paket dari halaman [**Releases**](https://github.com/aeriacreative/obs-aeria-advanceddisplay/releases). Tutup OBS Studio sebelum memasang plugin.

### Opsi A — ProgramData ZIP (OBS 33+, direkomendasikan)
Format modern ini membuat plugin tetap aman saat OBS diperbarui.

1. Unduh `aeria-advanceddisplay-v0.4.0-programdata-x64.zip`.
2. Ekstrak folder `aeria-advanceddisplay` ke:
   ```text
   C:\ProgramData\obs-studio\plugins\
   ```
   *(Tekan `Win + R`, tempel `%ProgramData%\obs-studio\plugins`, lalu Enter. Buat folder `plugins` bila belum ada.)*
3. Struktur akhirnya:
   ```text
   C:\ProgramData\obs-studio\plugins\
   └─ aeria-advanceddisplay\
      ├─ aeria-advanceddisplay.dll
      └─ data\
         ├─ locale\en-US.ini
         └─ shaders\*.effect
   ```
4. Jalankan OBS Studio.

### Opsi B — Windows x64 ZIP (portable / OBS lama)
Untuk instalasi portable atau OBS yang memakai layout lama.

1. Unduh `aeria-advanceddisplay-v0.4.0-windows-x64.zip`.
2. Ekstrak isinya langsung ke root OBS Studio (mis. `C:\Program Files\obs-studio\` atau folder portable):
   ```text
   obs-studio\
   ├─ obs-plugins\64bit\aeria-advanceddisplay.dll
   └─ data\obs-plugins\aeria-advanceddisplay\
      ├─ locale\en-US.ini
      └─ shaders\*.effect
   ```
3. Jalankan OBS Studio.

### Verifikasi
- Buka **Tools** dan pastikan ada menu **Advanced Display**, **Start Advanced Display**, dan **Stop Advanced Display**.
- Log OBS akan menampilkan:
  ```text
  Loading aeria-advanceddisplay v0.4.0 by Aeria Creative
  Plugin aeria-advanceddisplay loaded successfully.
  ```

---

## Panduan Cepat

1. Buka **Tools → Advanced Display**.
2. Klik **+** pada **Virtual Canvas** untuk membuat canvas. Jika belum ada canvas, viewport menampilkan `No Virtual Canvas — Click '+' to create one`.
3. Atur resolusi di panel **Canvas Settings**.
4. Klik **+** pada **Canvas Sources**:
   - tambahkan Program Out / Scene / Source sebagai input;
   - tambahkan Frame sebagai zona potongan output;
   - tambahkan Output Masking bila perlu.
5. Di tab **Canvas Input**, atur posisi, ukuran, rotasi, crop, flip, dan masking sumber.
6. Di tab **Canvas Output**:
   - pilih **Edit Point** untuk menarik sudut/titik grid;
   - pilih **Transform** untuk mengubah bounding box Frame;
   - naikkan **Sub X / Sub Y** untuk mapping melengkung.
7. Pilih monitor pada **Output Projector**, lalu klik **Start Output Projector** atau **Start Window Projector**.
8. Klik **Save & Close**. Config tersimpan otomatis.
9. Untuk show berikutnya, gunakan **Tools → Start Advanced Display**.

Perilaku tambahan:
- **Cancel** mengembalikan model ke snapshot JSON saat editor dibuka.
- **Save & Close**, `closeEvent`, `hideEvent`, cleanup scene collection, exit, dan unload melepaskan refcount preview editor.
- Perubahan tema OBS memicu repolish widget dan refresh warna overlay viewport.

---

## Shortcut Editor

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

## Build dari Source

### Prasyarat
- Windows 10/11 64-bit
- Visual Studio 2022 dengan **Desktop development with C++** (MSVC v143)
- CMake `3.28`–`3.30`
- PowerShell 5.1+
- OBS sources `31.1.1`, Prebuilt obs-deps `2025-07-11`, dan Qt6 `2025-07-11` (diunduh otomatis oleh CMake preset)

### Langkah Build
```powershell
git clone https://github.com/aeriacreative/obs-aeria-advanceddisplay.git
cd obs-aeria-advanceddisplay
powershell -NoProfile -ExecutionPolicy Bypass -File .\build_and_install.ps1
```

Skrip akan:
1. Menjalankan `cmake --preset windows-x64`.
2. Build `RelWithDebInfo` dengan MSVC.
3. Memasang plugin ke OBS portable yang terdeteksi (atau folder yang diberikan lewat `-ObsDir`).
4. Membuat dua ZIP di `dist/`:
   - `aeria-advanceddisplay-v0.4.0-windows-x64.zip`
   - `aeria-advanceddisplay-v0.4.0-programdata-x64.zip`

Parameter opsional:
```powershell
.\build_and_install.ps1 -ObsDir "D:\OBS-Studio" -Version "0.4.0"
```

### Path Instalasi Manual
Layout modern/OBS 33+:
```text
<obs-root>\plugins\aeria-advanceddisplay\aeria-advanceddisplay.dll
<obs-root>\plugins\aeria-advanceddisplay\data\locale\
<obs-root>\plugins\aeria-advanceddisplay\data\shaders\
```

Layout legacy:
```text
<obs-root>\obs-plugins\64bit\aeria-advanceddisplay.dll
<obs-root>\data\obs-plugins\aeria-advanceddisplay\
```

---

## Struktur Proyek

```text
aeria-advanceddisplay/
├─ assets/                      # Gambar dokumentasi (hero)
├─ cmake/                       # Skrip build plugin OBS
├─ data/
│  ├─ locale/en-US.ini          # String menu/judul
│  └─ shaders/
│     ├─ homography_warp.effect # Warp 4 titik
│     ├─ mesh_warp.effect       # Warp mesh subdivision
│     └─ output_mask.effect     # Output masking
├─ src/
│  ├─ core/
│  │  ├─ display-model.*        # Singleton model + undo/redo + signal
│  │  ├─ display-serializer.*   # JSON <-> structs
│  │  └─ display-types.hpp      # Tipe data & transform
│  ├─ frontend/
│  │  ├─ advanced-display-window.cpp
│  │  ├─ interactive-viewport.* # obs_display + overlay GPU
│  │  ├─ canvas-list-widget.*
│  │  ├─ sources-list-widget.*
│  │  ├─ canvas-settings-panel.*
│  │  ├─ sources-settings-panel.*
│  │  └─ style-constants.hpp
│  ├─ render/
│  │  ├─ canvas-source-obs.*    # OBS source internal
│  │  ├─ homography-solver.*    # Solver matriks homografi
│  │  ├─ projector-manager.*    # Buka/tutup projector
│  │  └─ video-feed-capture.*   # Refcount source preview
│  ├─ plugin-main.*             # Entry point, menu Tools, config
│  └─ plugin-macros.h           # Metadata & versi
├─ build_and_install.ps1        # Build, install, packaging
├─ buildspec.json               # Spesifikasi build OBS
├─ CMakeLists.txt
├─ LICENSE                      # GNU General Public License v2.0
└─ README.md
```

---

## Konfigurasi

Config disimpan lewat `obs_module_config_path("config.json")` dan ditulis dengan `obs_data_save_json_safe(..., "tmp", "bak")`. Ringkasan schema:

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
          "visible": true,
          "locked": false,
          "input": {
            "x": 0, "y": 0, "width": 1920, "height": 1080,
            "crop_left": 0, "crop_top": 0,
            "crop_right": 0, "crop_bottom": 0,
            "rotation": 0, "flip_h": false, "flip_v": false,
            "opacity": 1.0
          },
          "output": {
            "pos_x": 0, "pos_y": 0,
            "width": 1920, "height": 1080,
            "scale_x": 1, "scale_y": 1,
            "rotation": 0, "flip_h": false, "flip_v": false,
            "subdivision_x": 1, "subdivision_y": 1,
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
- `output_mask` hanya dipakai source bertipe `6`.
- `subdivision` adalah field legacy; render memakai `subdivision_x` dan `subdivision_y`.
- `grid_points` berisi `(subdivision_x + 1) * (subdivision_y + 1)` titik.
- Jika `canvases` kosong, serializer mengembalikan config default dengan `canvases` kosong pula.

---

## Arsitektur & Render Pipeline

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

Render pipeline:
1. `CanvasSourceVideoRender` mengambil snapshot canvas dan memasang guard siklus.
2. `RenderCanvasWithTexRender` membuat render target offscreen.
3. Zona input dirender ke tekstur komposit. Crop memakai tekstur crop sementara per kedalaman; rotasi/flip memakai matriks OBS.
4. Zona Frame mengambil UV dari `input.x/y/width/height`. Bila Frame punya masking, shader warp menghitung alpha mask dari `mask_rect`, `mask_feather`, dan `mask_invert`:
   - subdivision `1x1` → inverse homography + `homography_warp.effect`;
   - subdivision `>1` → grid mesh + `mesh_warp.effect`;
   - tanpa Frame → komposit langsung digambar penuh.
5. **Output Masking** merender hasil komposit zona Frame ke texrender sementara, membangun coverage mask, lalu `output_mask.effect` mengalikan `image` dengan `mask.r`. Hanya jalur **Canvas Output** yang memakai mask ini.
6. `InteractiveViewport` menampilkan tab Input/Output beserta overlay border, selection box, handle, pin, grid, snap guide, marquee, dan label lewat `obs_display` pada graphics thread.

Pengaman recursive render:
- `kMaxRenderDepth = 8`
- thread-local set untuk canvas ID, OBS source, texrender, dan context
- `DoesObsSourceContainBlockedCanvas` melakukan traversal untuk mendeteksi siklus
- peringatan siklus hanya dicatat sekali per pasangan owner/target

---

## Riwayat Perubahan

### v0.4.0 — Undo/redo menyeluruh & drag daftar dihapus
- **Drag & drop daftar dihapus**: Virtual Canvas, zona Frame/MSK, dan zona input Canvas Sources kembali menjadi daftar biasa. Pengurutan lewat tombol **Up/Down** dan menu **Order → Move Up/Move Down**.
- **Undo/redo diperbaiki**: langkah undo tidak lagi melompati satu snapshot, sehingga satu undo hanya membatalkan satu perubahan.
- **Transform input tercatat**: posisi, ukuran, crop, rotation, flip, opacity, dan masking Frame lewat spinbox/tombol kini masuk undo.
- **Output tercatat**: corner pin, posisi/ukuran/scale/rotation, flip output, dan Reset Perspective.
- **Subdivision & mesh tercatat**: perubahan Sub X/Y, Reset Subdivision, serta geser titik mesh/corner di viewport.
- **Masking tercatat**: shape/feather/invert, masking Frame, geser titik mask, tambah titik, hapus titik, dan Reset Mask.
- **TestCard & Canvas Feed tercatat**.
- **Preview tidak melompat setelah undo**: zoom/pan dipertahankan dan langsung disinkronkan.

<details>
<summary><strong>Riwayat versi sebelumnya (v0.2.9 – v0.3.9)</strong></summary>

### v0.3.9 — Drag & drop daftar selalu bisa diulang
- Drag dimulai manual dari `mouseMoveEvent`, tidak bergantung pada state internal `QAbstractItemView`.
- Identitas baris disimpan saat drag dimulai.
- Daftar tidak dibangun ulang selama drag berjalan; state view dibersihkan setelah drop.

### v0.3.8 — Perbaikan drag & drop dan titik mask
- Drag & drop tidak lagi menghilangkan item.
- Titik mask bebas keluar dari kotak transform, termasuk titik tambahan Rectangle.

### v0.3.7 — Penomoran MSK, edit titik, dan drag & drop
- Label menjadi **Output Masking**; bentuk hanya **Rectangle** dan **Circle**.
- Penomoran mask berurutan per bentuk (`Mask Rect 1`, `Mask Circle 1`, dst.).
- MSK selalu bisa dipilih; titik polygon bebas; hapus titik lewat klik kanan (minimum 3 titik).
- Drag & drop daftar ditambahkan; subdivision memakai homografi yang sama dengan render 1x1.

### v0.3.6 — Penyempurnaan MSK
- MSK pindah ke zona atas bersama Frame.
- Panel lebih ringkas; titik Freeform bisa ditambah dengan klik dua kali.

### v0.3.5 — Output Masking (MSK)
- Masking output-only dengan bentuk Rectangle/Circle/Freeform (Freeform dihapus di v0.3.7).
- Invert, feather, irisan antar-mask, undo per langkah, dan serialisasi `output_mask`.

### v0.3.4 — Penyempurnaan Frame Masking
- Undo/redo masking dengan burst ±600 ms.
- Preview masking di Canvas Input dan slider Feather.

### v0.3.3 — Frame Masking
- Field `Mask Left/Top/Right/Bottom`, `Feather`, dan `Invert Mask` per Frame.
- Mask dihitung langsung di shader warp; interaksi **Alt + drag**.

### v0.3.2 — Perbaikan Canvas Output
- Feed `Canvas Output` tidak lagi blank; composite output dirender langsung ke tekstur plugin.
- Crop/rotation/flip konsisten untuk kedua feed; proteksi rekursi tetap berlaku.

### v0.3.1 — TestCard
- TestCard menjadi generator pola uji per Frame (checker, crosshair, lingkaran, label).
- Auto Color, 2nd Color, ukuran checker, Motion Test gradient sweep.
- Virtual Canvas sebagai sumber dengan pilihan Canvas Feed Input/Output.
- UI full Bahasa Inggris.

### v0.3.0 — Perbaikan T3–T9
- Z-order konsisten, grid dinormalkan, window projector di-restore saat startup.
- Lokalisasi label utama, recursive mutex + getter terkunci.
- Tombol Cancel benar-benar membatalkan perubahan; build script portabel.
- Frame terkunci saat Edit Point; tombol **Reset Subdivision**.

### v0.2.9
- Config tanpa canvas aman (tidak mengakses `canvases[0]`).
- `ProjectorManager` menutup projector yang dilacak saat Stop.
- Crop Program Out/Scene/OBS Source tampil benar di Canvas Input.

</details>

---

## Keterbatasan

- Stop projector hanya menutup jendela projector yang dibuka/dilacak plugin; projector yang dibuka manual langsung dari OBS tidak diklaim.
- TestCard menggambar pola di rect input tiap Frame; Frame yang rect input-nya overlap akan saling menimpa pola.
- Lokalisasi mencakup label menu/tombol/panel utama; sebagian label panel lain masih hard-coded.
- Model memakai recursive mutex dan getter pencarian yang terkunci; getter yang mengembalikan pointer mentah masih menyisakan pemakaian tanpa lock setelah pemanggilan.
- Build resmi saat ini ditargetkan untuk Windows x64.

---

## Lisensi

Proyek ini dilisensikan di bawah **GNU General Public License v2.0 (GPL-2.0)** — lihat file [LICENSE](LICENSE) untuk teks lengkap.

Lisensi ini kompatibel dengan ketentuan lisensi Open Broadcaster Software (OBS Studio).

---

## Dukungan & Komunitas

Jika **Aeria Advanced Display** membantu alur produksi Anda, dukungan untuk pengembangan berkelanjutan sangat dihargai:

<div align="center">
  <a href="https://buymeacoffee.com/aeriacreative" target="_blank">
    <img src="https://cdn.buymeacoffee.com/buttons/v2/default-yellow.png" alt="Buy Me A Coffee" width="200" />
  </a>
</div>

- ☕ **Buy Me a Coffee:** [buymeacoffee.com/aeriacreative](https://buymeacoffee.com/aeriacreative)
- 🔗 **Linktree & Socials:** [linktr.ee/aeriacreative](https://linktr.ee/aeriacreative)
- ✉️ **Contact:** aeriacreative@gmail.com
- 🐞 **Issues:** [github.com/aeriacreative/obs-aeria-advanceddisplay/issues](https://github.com/aeriacreative/obs-aeria-advanceddisplay/issues)
