<!--
  Rapor 3. Bölüm (Kişi 3, Adım 11). Kaynak kodu satırı içermez.
  Tablo 3.2 ve grafiklerdeki değerler outputs/deney1.csv ... outputs/deney5.csv dosyalarındandır.
  Deney 3 için kurtarmalı çalıştırma (outputs/deney3.csv) kullanılmıştır.
  PDF yerleşimi: Şekil 3.1-3.2 ve 3.4-3.5 tablo içinde yan yanadır; Şekil 3.3 tam genişliktedir.
-->

## e. Deneyler

### e.1 Kurulum

Beş deneyin her biri 60 saniye çalıştırılmıştır. Ölçümler program kapanırken CSV dosyasına yazılmış, ayrıntılar log dosyasından okunmuştur.

*Tablo 3.1 — Deneylerin kurulumu*

| Deney | İş parçacıkları | Tampon | Bekleme aralığı |
|---|---|---|---|
| 1 – Düşük yük | 2 üretici, 2 tüketici | A[6] | Hepsi 10 ms |
| 2 – Yüksek yük | 10 üretici, 10 tüketici | A[20] | Hepsi 10 ms |
| 3 – Kilitlenme | 4 üretici, 4 zincirli tüketici, 1 saf tüketici | A[5], B[5] | Hepsi 10 ms |
| 4 – Darboğaz | 4 üretici, 10 tüketici | A[5] | Üretici 50 ms, tüketici 10 ms |
| 5 – Döngüsel | 2 üretici, 8 zincirli tüketici, 2 saf tüketici | A[5], B[5] | Üretici 100 ms, tüketici 10 ms |

Deney 1, 2 ve 4 Windows'ta, Deney 3 ve 5 Linux'ta çalıştırılmıştır. Windows'ta uyku süresi yaklaşık 15 ms'lik adımlarla uygulandığı için 10 ms'lik bekleme gerçekte 15 ms'ye, 50 ms'lik bekleme 65 ms'ye yakın sürmüştür. Bu yüzden Windows'taki verimler ayarlanan aralıklardan hesaplanan değerlerin altındadır.

### e.2 Deney 1 — Düşük yük

İki üretici ve iki tüketici aynı hızda çalıştığı için sistem dengededir. 60 saniyede 8173 öğe üretilmiş, 8172 öğe tüketilmiştir; aradaki tek öğe kapanışta tamponda kalmıştır. Tampondaki öğe sayısı en çok 5 olmuş, tampon hiç dolmamıştır. Üreticiler bu nedenle yer beklememiş, yalnızca kilit için beklemiştir. Tüketiciler boş tamponda toplam 11 ms kadar durmuştur. İş parçacığı başına bekleme 0,2 saniyede kaldığından bu deney diğerleri için karşılaştırma noktası olarak kullanılmıştır.

### e.3 Deney 2 — Yüksek yük

İş parçacığı sayısı beş katına çıkınca toplam verim de 272,0'dan 1353,5 işlem/sn'ye, yani yaklaşık beş katına çıkmıştır. Çekişme ise daha hızlı artmış, 5941'den 68 432'ye, yaklaşık 11,5 katına yükselmiştir. Deney 1'de kilit alımlarının %36'sında, burada %76'sında kilit başkasındadır. R_A'yı aynı anda bekleyen iş parçacığı sayısı en çok 19 olmuştur, yani bir an için biri dışında hepsi kuyruktadır. Tampon yine dolmamış, en çok 11/20 olmuştur. Buradaki beklemenin neredeyse tamamı tampondan değil kilitten gelir.

### e.4 Deney 4 — Darboğaz

**Beklenti.** Dört üretici 50 ms'de bir öğe üretirse giriş en fazla 80 öğe/sn olur. On tüketici bunun çok üstünde bir hızla tüketebilir. Bu yüzden tamponun çoğunlukla boş kalması ve tüketicilerin beklemesi beklenir.

**Yorum.** Sonuç beklentiye uymuştur. Üretim 61,5 öğe/sn'de kalmış, üretilen 3698 öğenin hepsi tüketilmiştir. Her tüketici 60 saniyenin yaklaşık 54 saniyesini boş tamponda bekleyerek geçirmiş ve yalnızca 365–376 öğe alabilmiştir. Üreticiler ise dolu tamponla hiç karşılaşmamıştır; toplam beklemeleri 0,05 saniyedir. Öğeler tüketicilere dengeli dağılmış, hiçbiri aç kalmamıştır. Bu deneyde 14 iş parçacığı çalıştığı halde verim, 4 iş parçacıklı Deney 1'in yarısından azdır. Hızı en yavaş taraf belirlediği için tüketici eklemek verimi artırmaz; üretici sayısını artırmak ya da üretim aralığını kısaltmak gerekir.

### e.5 Deney 3 ve Deney 5

Bu iki deneyin kurulumu ve ayrıntılı sonuçları d. bölümünün sonunda verilmiştir. Kısaca, Deney 3'te zıt kilit sırası yüzünden 1185 kilitlenme oluşmuş ve hepsi kurtarılmıştır. Deney 5'te tamponlar arasında döngü bulunduğu halde kilitlenme görülmemiştir.

## f. Performans Değerlendirmesi

*Tablo 3.2 — Beş deneyin karşılaştırması (60 sn, Deney 3 kurtarmalı)*

| Ölçüm | Deney 1 | Deney 2 | Deney 3 | Deney 4 | Deney 5 |
|---|---|---|---|---|---|
| Üretilen / tüketilen öğe | 8173 / 8172 | 40 651 / 40 651 | 882 / 872 | 3698 / 3698 | 3591 / 3591 |
| Toplam verim (işlem/sn) | 272,0 | 1353,5 | 29,2 | 123,0 | 119,5 |
| Üretici başına ort. bekleme (sn) | 0,19 | 1,67 | 57,9 | 0,05 | <0,01 |
| Tüketici başına ort. bekleme (sn) | 0,20 | 1,74 | 39,2 | 54,1 | 56,4 |
| Olay başına ort. kilit bekleme (ms) | 0,13 | 0,49 | 53,23 | 0,08 | 0,04 |
| İş parçacığı başına ort. bloke (sn) | 0,19 | 1,70 | 47,5 | 38,6 | 47,0 |
| En uzun tek bloke (ms) | 1,0 | 4,4 | 14 702 | 316 | 301 |
| Kaynak çekişmesi | 5941 | 68 432 | 5048 | 5050 | 102 |
| CPU kullanımı (%) | 1,33 | 5,91 | 0,75 | 0,94 | 0,53 |
| Kilitlenme sayısı | 0 | 0 | 1185 | 0 | 0 |
| Kilitlenme sıklığı (/dk) | 0 | 0 | 1183,2 | 0 | 0 |

Bekleme ve bloke satırları, bir iş parçacığının 60 saniye boyunca kilitte ve tamponda geçirdiği toplam sürenin ortalamasıdır. CPU kullanımı tek çekirdeğe göre hesaplanmıştır.

| ![Şekil 3.1](img/bolum3_verim.png) | ![Şekil 3.2](img/bolum3_bekleme.png) |
|:---:|:---:|
| *Şekil 3.1 — Toplam verim* | *Şekil 3.2 — Üretici ve tüketicinin ortalama beklemesi* |

**Verim ve bekleme.** En yüksek verim Deney 2'dedir (Şekil 3.1). Deney 4 ve 5'in verimi birbirine yakındır, çünkü ikisinde de girişi yavaş üreticiler sınırlar. En düşük verim Deney 3'tedir; aynı 10 ms'lik aralıklarla çalışan Deney 1'in yaklaşık dokuzda birine düşmüştür. Şekil 3.2 sorunun hangi tarafta olduğunu gösterir. Deney 4 ve 5'te yalnızca tüketiciler, Deney 3'te iki taraf da uzun süre bekler. Deney 1 ve 2'de üretici ve tüketici beklemeleri birbirine yakındır, yani yük dengelidir.

![Şekil 3.3 — Bloke süreleri](img/bolum3_bloke.png)

*Şekil 3.3 — İş parçacıklarının bloke geçirdiği süre oranı ve en uzun tek bloke*

**Bloke süresi.** Ortalama bloke süresi tek başına yeterli bir ölçü değildir. Deney 3 ile Deney 5'te bu oran hemen hemen aynıdır (%79,1 ve %78,3), ama nedenleri farklıdır. Deney 5'te iş parçacıkları sık sık uyanıp kısa süre çalışır ve en uzun tek bekleme 0,3 saniyedir. Deney 3'te bu süre 14,7 saniyeye çıkar. Bu yüzden boşta bekleme ile takılmayı ayırmak için en uzun tek bloke süresine ve kilitlenme sayısına da bakılmalıdır. Deney 2'de bloke oranı Deney 1'e göre yaklaşık dokuz kat artmış, yine de %2,8'de kalmıştır. Verimin düşmemesinin nedeni budur.

| ![Şekil 3.4](img/bolum3_cpu.png) | ![Şekil 3.5](img/bolum3_kilitlenme.png) |
|:---:|:---:|
| *Şekil 3.4 — CPU kullanımı* | *Şekil 3.5 — Dakikadaki kilitlenme sayısı* |

**CPU ve kilitlenme.** CPU kullanımı bütün deneylerde düşüktür (Şekil 3.4), çünkü bekleyen iş parçacıkları döngüde dönmek yerine uyur. En yüksek değer, en çok işlemin yapıldığı Deney 2'dedir (%5,91). Deney 4'te iş parçacıkları sürenin %64'ünü bloke geçirdiği halde CPU %1'in altındadır. Kilitlenme yalnızca Deney 3'te görülmüştür (Şekil 3.5). Deney 2'deki yoğun çekişme kilitlenmeye yol açmamıştır, çünkü iş parçacıkları aynı anda tek kilit tutar. Kilitlenmeyi belirleyen çekişmenin miktarı değil, kilitlerin alınma sırasıdır.

Deneyler iki farklı işletim sisteminde ve birer kez çalıştırıldığı için küçük farklar yorumlanmamıştır. Yukarıdaki sonuçlar büyük farklara dayanır.

## g. Sonuç

Projede sınırlı tamponlar üzerinde çalışan çok iş parçacıklı bir üretici–tüketici sistemi, kilit ve bekleme takibi yapan bir senkronizasyon katmanı ve kilitlenme izleyicisi geliştirilmiştir. Beş deney de 60 saniye sonunda düzgün kapanmıştır.

Deneylerden üç sonuç çıkmıştır. Birincisi, yük dengeliyse iş parçacığı eklemek verimi artırır, ancak kilit çekişmesi verimden daha hızlı büyür. Tek tamponlu bu yapıda iş parçacığı sayısı daha da artırılırsa R_A kilidinin sınırlayıcı olması beklenir. İkincisi, üretici ve tüketici hızları farklıysa verimi yavaş taraf belirler, hızlı taraf boşta bekler. Üçüncüsü, zıt kilit sırası verimi neredeyse sıfıra indirebilir. Tespit ve kurtarma sistemi ayakta tutar, ama asıl çözüm kilitleri her yerde aynı sırada almaktır.

Çalışmanın eksik yanı, deneylerin aynı bilgisayarda tekrarlanmamış olmasıdır. İleride her deney aynı ortamda birkaç kez çalıştırılıp ortalaması alınabilir, tampon boyutunun etkisi ayrıca ölçülebilir ve tampon düzeyindeki kilitlenmeler için de kurtarma eklenebilir.
