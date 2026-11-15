# Aeria Advanced Display for OBS Studio

**Aeria Advanced Display** (`aeria-advanceddisplay`) adalah plugin canggih untuk OBS Studio 32 & 33+ yang menghadirkan kapabilitas **Advanced Output & Video Mapping** (terinspirasi dari sistem *Advanced Output* pada Resolume Arena), dirancang khusus dan terintegrasi penuh dengan ekosistem OBS Studio.

---

## 🌟 Fitur Utama

- **Virtual Canvas Mandiri**:
  - Buat beberapa Virtual Canvas terpisah (cth: *Canvas Utama*, *Canvas LED*, *Stage Left/Right*).
  - Resolusi kustom (1920x1080, 3840x1080, 5760x1080, dsb.) tanpa mengubah resolusi kanvas utama OBS.
- **Model Sumber Berlapis (Framed Layering)**:
  - Panel **Canvas Sources** terbagi menjadi 2 zona visual dengan garis pemisah tipis (*thin separator*):
    - **Zona Atas (FRAMES)**: `FRAME 1`, `FRAME 2`, `FRAME 3`... (potongan irisan pemetaan).
    - **Garis Pemisah Tipis**: Pembatas visual rapi.
    - **Zona Bawah (INPUT SOURCES)**: `PROGRAM OUT`, `SCENE A`, `CANVAS`, sumber OBS lainnya.
  - Pada **Canvas Input**, posisi Program Out dan Scene dapat digeser, diskalakan, dan diposisikan secara bebas.
  - Frame di bagian atas secara otomatis memotong (*slice*) komposit layer apa pun yang berada di bawahnya.
- **Dual-Mode Canvas Output Warping**:
  - **Transform Mode**: Bounding box untuk translasi, rotasi, dan skala keseluruhan frame di canvas output.
  - **Edit Point Mode**: 4 titik sudut lingkaran (*corner handles*) dengan algoritma **True Projective Homography** (matriks $3 \times 3$ invers) yang bebas dari garis lipatan diagonal (*diagonal seam artifact*).
  - **Subdivision Mesh Grid**: Pilihan pembagian grid $1 \times 1$ (4 sudut), $2 \times 2$ (9 titik), $3 \times 3$ (16 titik), dan $4 \times 4$ (25 titik) untuk proyeksi pada bidang melengkung (*curved surface mapping*).
- **Multi-Monitor Projector Engine**:
  - Pilihan Output Projector per canvas dengan opsi `None` (mematikan projector) dan daftar seluruh monitor terdeteksi (`Monitor 1`, `Monitor 2`, dsb.).
  - Pilihan monitor tersimpan otomatis per canvas.
  - Tombol **Start Output Projector** (Fullscreen native borderless) & **Start Window Projector** (Windowed floating preview).
  - Berpindah monitor secara live dan instan saat projector sedang aktif.
  - Projector tetap aktif berjalan di background setelah menekan **Save & Close**.
- **Aksi Cepat Menu Tools**:
  - `Tools > Advanced Display`: Membuka jendela editor pemetaan utama.
  - `Tools > Start Advanced Display`: Menyalakan seluruh projector yang telah dikonfigurasi tanpa membuka jendela editor.
  - `Tools > Stop Advanced Display`: Mematikan seluruh projector seketika.
- **Interactive Viewport**:
  - Kontrol zoom: `[-]` `[ 33% ]` `[+]` dan dropdown preset skala (`Fit`, `50%`, `100%`, `200%`).
  - Snapping visual pintar ke batas canvas dan edge frame lain.
  - History Undo & Redo (hingga 50 langkah).
  - Ekspor & Impor preset konfigurasi format file `.json`.
- **Desain UI Khas Aeria Creative**:
  - Dark palette (`#121418`, `#1C202A`, aksen cyan `#00D2FF`, border `#363E52`).
  - Font bersih Segoe UI dengan tombol vector painted dan context menu modern.
  - Tautan kredit interaktif: `Aeria Advanced Display (github.com/aeriacreative)`.

---

## 🖥️ Alur Kerja Penggunaan (Workflow)

1. Buka menu **Tools > Advanced Display**.
2. Pada panel **Virtual Canvas** (kiri atas), pilih atau buat canvas baru (cth: `Canvas Utama`).
3. Pada panel **Canvas Settings** (kanan atas), tentukan resolusi canvas (misal `1920x1080` atau `3840x1080`).
4. Pada panel **Canvas Sources** (kiri bawah):
   - Klik `+` dan tambahkan **PROGRAM OUT** atau **SCENE** (akan otomatis masuk ke zona bawah).
   - Klik `+` dan tambahkan **FRAME** (akan otomatis masuk ke zona atas). Tambahkan hingga 3 FRAME (FRAME 1, FRAME 2, FRAME 3).
5. Pada tab **Canvas Input** (tengah):
   - Geser dan atur letak Program Out / Scene sesuai kebutuhan.
   - Atur posisi dan ukuran FRAME 1, 2, dan 3 di atasnya. Frame akan memotong area komposit di bawahnya.
6. Pada panel **Canvas Settings**:
   - Pilih monitor tujuan pada dropdown **Output Projector** (misal `Monitor 2`).
   - Klik **Start Output Projector** untuk menampilkan ke layar fisik / projector.
7. Pindah ke tab **Canvas Output**:
   - Klik **Edit point** untuk menarik 4 titik sudut masing-masing frame agar pas sempurna dengan bidang panggung / keystone projector.
   - Jika layar melengkung, pilih **Subdivision** ($2 \times 2$ atau $3 \times 3$) dan tarik titik grid interior.
8. Klik **Save & Close**. Konfigurasi tersimpan dan projector tetap menyala di background.
9. Saat show berikutnya, Anda dapat langsung mengklik **Tools > Start Advanced Display** untuk menyalakan semua projector sekaligus!

---

## 📦 Instalasi

Plugin tersedia dalam 2 format paket rilis ZIP di folder `dist/`:

### 1. Modern / ProgramData / Portable (OBS 33+)
- File: `aeria-advanceddisplay-v0.0.1-programdata-x64.zip`
- Ekstrak folder `aeria-advanceddisplay` langsung ke dalam folder:
  - **OBS Portable**: `<obs-portable-root>\plugins\`
  - **OBS Windows Installer**: `%ProgramData%\obs-studio\plugins\`

### 2. Standard / Legacy (OBS 31-32)
- File: `aeria-advanceddisplay-v0.0.1-windows-x64.zip`
- Ekstrak isi file ZIP langsung ke root direktori instalasi OBS Studio (`obs-plugins\64bit\...` dan `data\obs-plugins\...`).

---

## 🛠️ Kompilasi dari Source

### Kebutuhan:
- Windows 10/11 x64
- Visual Studio 2022 (MSVC v143+) dengan C++20
- CMake 3.28+
- Pre-built OBS SDK & Qt6 (sudah terkonfigurasi via `.deps`)

### Langkah Build Otomatis:
Jalankan skrip PowerShell:
```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\build_and_install.ps1
```
Skrip ini akan secara otomatis:
1. Menjalankan konfigurasi CMake dengan preset `windows-x64`.
2. Mengompilasi library DLL dengan konfigurasi `RelWithDebInfo`.
3. Memasang plugin ke OBS portable yang terdeteksi di workspace.
4. Membuat 2 paket rilis ZIP di folder `dist/`.

---

## 📄 Lisensi & Kredit

- **Author**: Aeria Creative
- **Repository**: [github.com/aeriacreative](https://github.com/aeriacreative)
- **Website**: [linktr.ee/aeriacreative](https://linktr.ee/aeriacreative)
- **Credit**: Aeria Advanced Display (github.com/aeriacreative)
