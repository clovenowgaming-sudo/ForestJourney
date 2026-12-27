# Forest Journey

Game jelajah hutan first-person untuk Android: C++ (NDK) + Kotlin, renderer OpenGL ES 3.x buatan sendiri.

## Build dari Termux (tanpa PC)

```sh
pkg install git gh unzip
termux-setup-storage
cd ~ && unzip ~/storage/downloads/ForestJourney.zip && cd ForestJourney
git config --global user.name  "NamaKamu"
git config --global user.email "emailkamu@example.com"
git init -b main && git add . && git commit -m "Forest Journey"
gh auth login
gh repo create forest-journey --private --source=. --push
gh run watch
gh run download -n ForestJourney-apk -D ~/storage/downloads/
```

Kalau build gagal: `gh run view --log-failed`.

## Tekstur
Lima material dan semua bagian pohon memakai tekstur asli 2K CC0 (lihat `ASSETS.md`). Build akan gagal kalau file-nya tidak ada.
Resolusi 2048 px aktif di preset Tinggi, Ultra, atau tombol Coba Tekstur 2K; Kentang 512 dan Sedang 1024
memakai versi kecil dari foto yang sama. Angka resolusi yang sedang tampil ada di layar.

## Kontrol
- Setengah kiri layar: joystick. Setengah kanan: geser untuk melihat.
- LARI (tekan sekali untuk nyala/mati), LOMPAT.
- Foto: joystick menerbangkan kamera (arah mengikuti pandangan), atur FOV dan jam, simpan.
- Spot: jarak dan arah ke 5 pemandangan, serta tombol kembali ke awal.
- Grafik: preset, opsi satuan, "Coba Tekstur 2K", cuaca, jam, volume.

## Struktur
| File | Isi |
|---|---|
| `app/src/main/cpp/world.*`    | medan, sungai, air terjun, jalur, spot, sebaran objek |
| `app/src/main/cpp/meshes.*`   | pembuat model batu, semak, pakis, rumput |
| `tools/fetch_models.py`       | unduh, sederhanakan, dan kemas model pohon |
| `app/src/main/cpp/textures.*` | streaming mip ASTC/ETC2 dan batas memori |
| `app/src/main/cpp/renderer.*` | bayangan, impostor, instancing, air, efek layar |
| `app/src/main/cpp/shaders.h`  | semua GLSL |
| `app/src/main/cpp/engine.*`   | gerak pemain, waktu, cuaca, penemuan spot |
| `app/src/main/java/...`       | UI, preset, pengaman 2K, audio, foto |

## Tes di desktop Linux (opsional)
```sh
g++ -std=c++17 -O2 app/src/main/cpp/{world,meshes,textures,renderer,engine}.cpp tools/host/main.cpp -o host -lGLESv2 -lEGL -lpthread
python3 tools/fetch_assets.py && python3 tools/fetch_models.py
EGL_PLATFORM=surfaceless ./host app/src/main/assets out.ppm 2 53.5 46 -0.6 0.05 9
g++ -std=c++17 -O2 app/src/main/cpp/world.cpp tools/host/walk_test.cpp -o walk && ./walk
```

## Yang sudah dan belum diuji
Sudah: renderer jalan di Mesa (GLES 3.2, dan dipaksa 3.0 + ETC2), ganti preset berulang tanpa error GL,
shader lolos glslangValidator, C++ lolos clang/libc++, Kotlin lolos cek tipe (kompiler lama, API 23,
dengan dua API baru diganti sementara), kelima spot bisa dicapai berjalan kaki.

Belum: **APK belum pernah di-build**, **belum dicoba di HP**, **unduhan ambientCG dan Poly Haven belum dijalankan**
(diuji dengan file tiruan bernama sama), FPS belum diukur.

## Keterbatasan
- Tidak setara foto atau "RTX". Pohon memakai model Poly Haven yang disederhanakan jauh
  (LOD0 sekitar 14 ribu segitiga; daun menjadi kartu bertekstur). Batu, semak, dan rumput buatan kode.
- Penyederhana pohon belum pernah dijalankan pada model Poly Haven asli, hanya pada model tiruan.
  Kalau pohon tampak aneh (jarang, gundul, terlalu kecil), ubah `LODS` atau `TREES` di `tools/fetch_models.py`.
- IBL memakai mipmap cubemap langit, bukan prefilter GGX penuh.
- Refleksi hanya di air (screen-space + langit). Objek di luar layar tidak terpantul.
- Kabut volumetrik dan god rays adalah tiruan di ruang layar / shadow map.
- Streaming tekstur bertahap per mip untuk satu tingkat resolusi, bukan berdasarkan jarak.
- Batas memori mengatur tekstur material saja. Angka "GPU MB" adalah perkiraan.
- Perpindahan LOD ke impostor bisa terlihat meloncat.
- Compute shader (3.1) hanya untuk downsample bloom. Fitur 3.2 hanya untuk target render float.
- Suara disintesis, jadi burung dan air terdengar sederhana.
- Tidak ada berenang. Sungai dangkal dan bisa diseberangi.
- Game yang dimatikan paksa saat masih di layar akan dibuka dengan preset Kentang.
- Android 7-9: foto disimpan di folder aplikasi, bukan galeri.
