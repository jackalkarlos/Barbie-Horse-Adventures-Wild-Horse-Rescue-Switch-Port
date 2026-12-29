# WHR Native Switch 0.11.4

Wild Horse Rescue'un ABD PS2 sürümü (SLUS_206.64) için Switch çalışma zamanı, statik çeviriciler ve derleme betikleri. Bu çalışma ps2-native-recomp üzerine kuruludur. Kaynak ve lisans bilgileri [NOTICE.txt](NOTICE.txt), [LICENSE](LICENSE) ve [LICENSE-MIT.txt](LICENSE-MIT.txt) dosyalarındadır.

Depoda disk görüntüsü, oyunun çalıştırılabilir dosyası, IRX modülleri, diskten çevrilmiş C++, video, ses, doku, kayıt, bellek dökümü veya NRO bulunmaz. Derleme için kendi diskinizden oluşturduğunuz yerel girdiler gerekir. Oyun içeriği taşıyan dosyaları Git'e eklemeyin.

## Oyun hızı ve kayıt

[Standart ayarlar](config/launch.txt) oyunun özgün zamanlamasını kullanır. `WHR_60FPS=0` ile açık arazide yaklaşık 30 farklı kare/sn hedeflenir. NTSC saati 60000/1001 adım/sn olarak kalır. `WHR_FORMAT_NEW_CARD=1` ilk yuvadaki eksik, boş veya tamamen silinmiş kartı biçimlendirilmiş olarak hazırlar. Kayıt için duraklatma menüsünden **Save game**, yükleme için ana menüden **Load Adventure** seçilir. Mevcut kart dosyasını ve yedeklerini koruyun.

[Ölçüm ayarlarını](config/measure.txt) geçici olarak `launch.txt` adıyla kullanabilirsiniz. `python3 scripts/whr_speed.py kareler-114.txt` ile NTSC hızını, bekleme sürelerini ve yorumlayıcıya düşen VU1 çağrılarını inceleyin. 1.00x tam hıza karşılık gelir.

## Oyun olmadan çeviricileri derleme

Linux, CMake, Ninja, Python 3, Clang 19 ve libc++ ile doğrulanan komutlar aşağıdadır.

```sh
cmake -S . -B build/tools -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_CXX_COMPILER=clang++-19 -DCMAKE_CXX_FLAGS=-stdlib=libc++ -DPS2_VULKAN=OFF
ninja -C build/tools eerecomp vurecomp ioprecomp
python3 scripts/whr_packets_test.py
```

## Yerel Switch derlemesi

1. Genel çeviri için `bash scripts/port.sh WHR /path/to/disc.bin --native-only` kendi diskinizi okur. Çıktılar `games/WHR` ve `generated/WHR` altındadır. Bu adımın gerektirdiği platform bağımlılıklarını `scripts/setup.sh` tanımlar.
2. Switch için üretilmiş çalışma ağacını `generated/WHR-ARM` konumunda hazırlayın. İlk hazırlıkta yerel `generated/WHR` ağacının bir kopyasını kullanın. Önceden özelleştirilmiş bir ağacın üzerine kopyalamayın. İsteğe bağlı 60 FPS seçeneğini eklemek için `python3 scripts/whr_timing.py` çalıştırılabilir. Betik tanımadığı zamanlama kodunu değiştirmez.
3. `python3 scripts/whr_static.py --ensure` yerel ELF üzerinden 700 statik VU1 kimliğini denetler ve eksik girişleri üretir. 0.11.4 derlemesinde ayrıca iki yerel kayıt vardır. Kendi kayıtlarınızı `python3 scripts/whr_vu_import.py /path/to/vu1` ile ekleyin. `python3 scripts/whr_vu.py generated/WHR-ARM` E117 döngüsünü hazırlar. Arazi optimizasyonunu derleme betiği uygular.
4. On IOP modülünü derlemek için çalışma zamanının `PS2_CAPTURE_MODULES` ile ürettiği yerel girdileri kullanın. `python3 scripts/whr_iop.py /path/to/disc.bin /path/to/capture generated/WHR-ARM` eşleşen Mode 2 diski bekler.
5. Switch tarafında devkitPro, devkitA64, libnx ve deko3d gerekir. `DEVKITPRO` değişkenini ve [derleme betiğindeki](scripts/whr_switch.sh) SDK yollarını yerel kuruluma göre ayarlayın. SDK dosyaları bu ağacın dışında tutulur.

```sh
JOBS=4 bash scripts/whr_switch.sh OFF
python3 scripts/whr_verify_nro.py
```

`OFF` PGO seçeneğidir. Yerel çıktı `build/switch-WHR/ps2run.nro` olur. Doğrulayıcı 0.11.4 derlemesindeki 702 VU1 girişini, işlev adreslerini, sürümü ve optimizasyon bayraklarını bekler. Kendi kayıtlarınız farklıysa aynı kapsamı elde edemeyebilirsiniz. Depo tek başına bu sürümün NRO dosyasını yeniden üretmeye yetmez.
