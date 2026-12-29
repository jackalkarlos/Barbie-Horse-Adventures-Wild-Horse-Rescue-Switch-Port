# WHR Native Switch 0.11.6

Wild Horse Rescue'un ABD PS2 sürümü (SLUS_206.64) için Switch çalışma zamanı, statik çeviriciler ve derleme betikleri. Bu çalışma ps2-native-recomp üzerine kuruludur. Kaynak ve lisans bilgileri [NOTICE.txt](NOTICE.txt), [LICENSE](LICENSE) ve [LICENSE-MIT.txt](LICENSE-MIT.txt) dosyalarındadır.

Depoda disk görüntüsü, oyunun çalıştırılabilir dosyası, IRX modülleri, diskten çevrilmiş C++, video, ses, doku, kayıt, bellek dökümü veya NRO bulunmaz. Derleme için kendi diskinizden oluşturduğunuz yerel girdiler gerekir. Oyun içeriği taşıyan dosyaları Git'e eklemeyin.

## Oyun hızı ve kayıt

[Standart ayarlar](config/launch.txt) NTSC saatini saniyede 60000/1001 adımda, oyun mantığını yaklaşık 30 güncellemede tutmayı hedefler. `WHR_GAME_RATE=1` ile saat geride kaldığında yoğun sahnelerde bazı çizim listeleri ve bunların bir sonraki güncellemedeki gönderimleri birlikte atlanır. Son tamamlanan resim ekranda kalır. Böylece hareket daha az akıcı görünebilir. Cihazın kapasitesine bağlı olarak oyun saati de geride kalabilir.

0.11.6 sürümünde `WHR_IDLE_WAIT=1` aynı işlemci dilimi içinde yinelenen saat sorgularını topluca ilerletir. Çalışmaya hazır başka bir öncelikli iş varsa veya zamanlama denetimleri geçmezse döngü normal çalışır. Yük azaldığında çizim sıklığı daha hızlı yükselir. Hedef 10'da kalırsa oyun, birkaç ölçüm boyunca ek çizimlerin maliyetini de sınar. Belirgin yavaşlama olursa hedefi geri alır.

Standart ayarlarda `sdmc:/switch/whr-native/hiz-116.txt` her açılışta yenilenir. PC'de `python3 scripts/whr_rate_log.py hiz-116.txt` ile özet alın. Betik 0.11.5 günlüğünü de okur.

- `speed` sütununda 1.00 tam NTSC hızıdır.
- `draws` oyunun o aralıkta hazırladığı çizimlerin sayısıdır. Aynı görüntü ekranda birkaç kez gösterilebilir.
- `idle_polls` topluca ilerletilen saat sorgularını sayar.
- `queue_ms` kareyi pencere iş parçacığına iletirken `post_present()` içinde geçen toplam süredir. GPU dışındaki beklemeleri de kapsayabilir.

Saat sorgusu optimizasyonunu ayrı sınamak için `WHR_IDLE_WAIT=0` kullanın. Her güncellemeyi çizmek ve eski bekleme yöntemine dönmek için `WHR_GAME_RATE=0` seçin. `WHR_60FPS=1` de otomatik çizim azaltmayı kapatır.

`WHR_FORMAT_NEW_CARD=1` ilk yuvadaki eksik, boş veya tamamen silinmiş kartı biçimlendirilmiş olarak hazırlar. Kayıt için duraklatma menüsünden **Save game**, yükleme için ana menüden **Load Adventure** seçilir. Mevcut kart dosyasını ve yedeklerini koruyun.

[Ölçüm ayarlarını](config/measure.txt) geçici olarak `launch.txt` adıyla kullanabilirsiniz. `python3 scripts/whr_speed.py kareler-116.txt` ile NTSC hızını, bekleme sürelerini ve yorumlayıcıya düşen VU1 çağrılarını inceleyin. 1.00x tam hıza karşılık gelir.

## Oyun olmadan çeviricileri derleme

Linux, CMake, Ninja, Python 3, Clang 19 ve libc++ ile doğrulanan komutlar aşağıdadır.

```sh
cmake -S . -B build/tools -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_CXX_COMPILER=clang++-19 -DCMAKE_CXX_FLAGS=-stdlib=libc++ -DPS2_VULKAN=OFF
ninja -C build/tools eerecomp vurecomp ioprecomp
python3 scripts/whr_packets_test.py
clang++-19 -std=c++20 -stdlib=libc++ -Iruntime/include tests/whr_rate.cpp -o build/rate-test
./build/rate-test
```

## Yerel Switch derlemesi

1. Genel çeviri için `bash scripts/port.sh WHR /path/to/disc.bin --native-only` kendi diskinizi okur. Çıktılar `games/WHR` ve `generated/WHR` altındadır. Bu adımın gerektirdiği platform bağımlılıklarını `scripts/setup.sh` tanımlar.
2. Switch için üretilmiş çalışma ağacını `generated/WHR-ARM` konumunda hazırlayın. İlk hazırlıkta yerel `generated/WHR` ağacının bir kopyasını kullanın. Önceden özelleştirilmiş bir ağacın üzerine kopyalamayın. Switch betiği `python3 scripts/whr_timing.py` ile saati okuyan kodu ve bekleme döngüsünü denetler, çizim ve gönderim kararlarını yerel kaynakta eşleştirir. Denetlenen bölümlerin SHA-256 özetleri uyuşmazsa dosyayı değiştirmeden durur.
3. `python3 scripts/whr_static.py --ensure` yerel ELF üzerinden 700 statik VU1 kimliğini denetler ve eksik girişleri üretir. 0.11.6 derlemesinde ayrıca iki yerel kayıt vardır. Kendi kayıtlarınızı `python3 scripts/whr_vu_import.py /path/to/vu1` ile ekleyin. `python3 scripts/whr_vu.py generated/WHR-ARM` E117 döngüsünü hazırlar. Arazi optimizasyonunu derleme betiği uygular.
4. On IOP modülünü derlemek için çalışma zamanının `PS2_CAPTURE_MODULES` ile ürettiği yerel girdileri kullanın. `python3 scripts/whr_iop.py /path/to/disc.bin /path/to/capture generated/WHR-ARM` eşleşen Mode 2 diski bekler.
5. Switch tarafında devkitPro, devkitA64, libnx ve deko3d gerekir. `DEVKITPRO` değişkenini ve [derleme betiğindeki](scripts/whr_switch.sh) SDK yollarını yerel kuruluma göre ayarlayın. SDK dosyaları bu ağacın dışında tutulur.

```sh
JOBS=4 bash scripts/whr_switch.sh OFF
python3 scripts/whr_verify_nro.py
```

`OFF` PGO seçeneğidir. Yerel çıktı `build/switch-WHR/ps2run.nro` olur. Doğrulayıcı 0.11.6 derlemesindeki 702 VU1 girişini, işlev adreslerini, sürümü ve optimizasyon bayraklarını bekler. Kendi kayıtlarınız farklıysa aynı kapsamı elde edemeyebilirsiniz. Depo tek başına bu sürümün NRO dosyasını yeniden üretmeye yetmez.
