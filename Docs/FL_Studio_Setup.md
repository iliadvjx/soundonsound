# راهنمای نصب و راه‌اندازی Aurora Sustain در FL Studio

## ۱. دانلود فایل VST3 از GitHub Actions
1. پس از push کردن پروژه به مخزن GitHub، وارد تب **Actions** شوید.
2. روی آخرین اجرای workflow با نام **`Build Windows VST3 (FL Studio)`** کلیک کنید.
3. از بخش **Artifacts** فایل **`Aurora-Sustain-Windows-VST3`** را دانلود و از حالت zip خارج کنید.
4. درون آن پوشه‌ای به نام **`Aurora Sustain.vst3`** وجود دارد (کل پوشه را کپی کنید، نه فقط فایل داخلش را).

## ۲. نصب در FL Studio (ویندوز)
پوشه **`Aurora Sustain.vst3`** را دقیقاً در مسیر استاندارد VST3 ویندوز کپی کنید:
```
C:\Program Files\Common Files\VST3\Aurora Sustain.vst3
```
سپس در FL Studio:
1. از منوی بالا: **Options → Manage plugins**
2. روی دکمه **Find installed plugins** کلیک کنید.
3. پلاگین **Aurora Sustain** در لیست ظاهر می‌شود؛ ستاره کنارش را بزنید تا به منوی Mixer اضافه شود.
4. در Mixer روی ترک گیتار (Input)، پلاگین را از قسمت Effect slots لود کنید.

## ۳. تنظیم MIDI Footswitch و Expression Pedal در FL Studio
دو روش بسیار ساده وجود دارد:

### روش اول: ارسال مستقیم MIDI CC به پلاگین (توصیه‌شده)
1. **Options → MIDI settings**: پدال یا کنترلر MIDI خود را فعال (Enable) کنید و مثلاً یک **Port** مثل `1` به آن بدهید.
2. روی پنجره پلاگین **Aurora Sustain** در Mixer کلیک کنید و آیکون چرخ‌دنده (**Detailed settings / Wrapper**) بالای پنجره را بزنید.
3. به تب **Settings** بروید و در قسمت **MIDI Input port** همان عدد `1` را تنظیم کنید.
4. اکنون پدال‌ها مستقیماً با نگاشت پیش‌فرض کار می‌کنند:
   - `CC 80`: **Capture / Replace**
   - `CC 81`: **Release** (نگه‌داشتن ۲ ثانیه = Panic)
   - `CC 82`: **Layer On/Off**
   - `CC 83`: **Engine Cycle**
   - `CC 84`: **Echo On/Off**
   - `CC 85`: **Tap Tempo**
   - `CC 86`: **Undo Last Layer**
   - `CC 11`: **SOS Send (Expression Pedal)**
5. برای تغییر هر کدام: دکمه **ADV** داخل پلاگین را بزنید و روی **Learn** کنار عملکرد موردنظر کلیک کنید.

### روش دوم: Link to controller در FL Studio
از آنجاکه `Trigger Capture`، `Trigger Release`، `Trigger Panic` و `Layer` به‌صورت پارامتر قابل اتوماسیون تعریف شده‌اند:
- از منوی Wrapper پلاگین گزینه **Browse parameters** را بزنید و روی هر پارامتر راست‌کلیک کرده و **Link to controller...** را انتخاب کنید.

## ۴. خروجی دوم (اختیاری - Pad Bus)
اگر می‌خواهید صدای پدال/ساستین را به یک آمپ یا افکت جداگانه در FL Studio بفرستید:
1. آیکون چرخ‌دنده Wrapper → تب **Processing**.
2. خروجی دوم (**Pad Bus**) را به یک ترک Send/Insert دیگر در Mixer مسیردهی کنید.
*(به‌صورت پیش‌فرض خروجی دوم غیرفعال است تا روی هر میکسر استریوی ساده بدون دردسر کار کند.)*

---

## Quick English Summary
1. Download `Aurora-Sustain-Windows-VST3` from **GitHub Actions → Artifacts** and extract it.
2. Copy the entire `Aurora Sustain.vst3` folder to: `C:\Program Files\Common Files\VST3\`
3. In FL Studio: **Options → Manage plugins → Find installed plugins**.
4. To use a MIDI footswitch: enable your device in **MIDI Settings** (assign Input Port, e.g. `1`), then open the plugin **Wrapper → Settings → Input port = 1**.
5. Default CCs: `CC80` Capture, `CC81` Release (hold 2s = Panic), `CC82` Layer, `CC83` Engine Cycle, `CC84` Echo, `CC85` Tap Tempo, `CC86` Undo Layer, `CC11` SOS Send.
