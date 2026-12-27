# Aset dan lisensi

Tekstur diunduh saat build oleh `tools/fetch_assets.py` dari [ambientCG](https://ambientcg.com) (lisensi CC0 1.0).

| Dipakai untuk | ID aset    | Halaman                              |
|---------------|------------|--------------------------------------|
| Tanah hutan   | Ground037  | https://ambientcg.com/a/Ground037    |
| Jalan setapak | Ground048  | https://ambientcg.com/a/Ground048    |
| Batu          | Rock030    | https://ambientcg.com/a/Rock030      |
| Daun semak      | LeafSet024 | https://ambientcg.com/a/LeafSet024   |
| Rumput        | Grass004   | https://ambientcg.com/a/Grass004     |

## Model pohon (scan/foto CC0 dari Poly Haven, tekstur 2K)

Diunduh dan disederhanakan saat build oleh `tools/fetch_models.py`.

| Dipakai untuk | Aset               | Halaman                                   |
|---------------|--------------------|-------------------------------------------|
| Daun lebar    | jacaranda_tree     | https://polyhaven.com/a/jacaranda_tree    |
| Cemara        | fir_sapling_medium | https://polyhaven.com/a/fir_sapling_medium |
| Pohon muda    | fir_sapling        | https://polyhaven.com/a/fir_sapling       |

Semua tekstur permukaan berasal dari aset di atas; tidak ada tekstur buatan kode.
Batu, semak, pakis, rumput (bentuknya), medan, dan suara dibuat oleh kode. Air, awan, dan bintang dihitung shader.

Ganti aset: ubah `ASSETS` di `tools/fetch_assets.py` atau `TREES` di `tools/fetch_models.py`.
