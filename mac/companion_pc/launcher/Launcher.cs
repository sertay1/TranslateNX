// Dağıtılan tek dosya: TranslateNX_PC.exe. Program bunun içinde zip olarak durur (tools/pack_pc.py).
//
// İlk açılışta %LOCALAPPDATA%\TranslateNX\app klasörüne açılır, sonraki açılışlar doğrudan oradan başlar.
// Uygulama güncellenirken yenisini indirip `--update <pid>` ile çalıştırır: eski program kapanınca yerine
// geçilir ve kullanıcının elindeki exe de yenisiyle değiştirilir.
// Windows'taki hazır derleyici (.NET Framework 4, C# 5) ile derlenir.
using System;
using System.Diagnostics;
using System.Drawing;
using System.Globalization;
using System.IO;
using System.IO.Compression;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Threading;
using System.Windows.Forms;

static class Launcher {
    static readonly string Home = Path.Combine(
        Environment.GetEnvironmentVariable("LOCALAPPDATA") ?? Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "TranslateNX");
    static readonly string App = Path.Combine(Home, "app");
    static readonly string Exe = Path.Combine(App, "TranslateNX.exe");
    static readonly string Remembered = Path.Combine(Home, "launcher.txt");   // kullanıcının çalıştırdığı exe nerede

    [STAThread]
    static int Main(string[] args) {
        bool update = args.Length == 2 && args[0] == "--update";
        string self = Application.ExecutablePath;
        using (var one = new Mutex(false, @"Local\TranslateNX_Launcher")) {
            try { one.WaitOne(); } catch (AbandonedMutexException) { }
            try {
                if (update && !WaitExit(int.Parse(args[1]))) return 1;   // eski program hâlâ açık: hiçbir şeye dokunma
                Directory.CreateDirectory(Home);
                if (NeedsUnpack()) Splash.Run(Unpack);
                if (update) ReplaceRemembered(self);
                else File.WriteAllText(Remembered, self);
                Start("");
            } catch (Exception e) {
                if (update && File.Exists(Exe)) { Start("--update-failed"); return 1; }
                bool tr = CultureInfo.CurrentUICulture.TwoLetterISOLanguageName == "tr";
                string text = e is InUseException
                    ? (tr ? "TranslateNX zaten açık. Kapatıp yeniden deneyin." : "TranslateNX is already open. Close it and try again.")
                    : (tr ? "TranslateNX başlatılamadı: " : "TranslateNX could not start: ") + e.Message;
                MessageBox.Show(text, "TranslateNX", MessageBoxButtons.OK, MessageBoxIcon.Warning);
                return 1;
            } finally { one.ReleaseMutex(); }
        }
        Delete(App + ".old");
        return 0;
    }

    class InUseException : Exception { }

    static bool WaitExit(int pid) {
        try { using (var p = Process.GetProcessById(pid)) return p.WaitForExit(60000); }
        catch (ArgumentException) { return true; }
    }

    /// Aynı sürümün başka derlemesi ya da daha eskisi kuruluysa açılır; daha yenisi kuruluysa o kullanılır.
    static bool NeedsUnpack() {
        string stamp = Path.Combine(App, "build.txt");
        if (!File.Exists(Exe) || !File.Exists(stamp)) return true;
        string[] have = File.ReadAllText(stamp).Trim().Split(' ');
        Version v;
        int files;
        if (have.Length != 3 || !Version.TryParse(have[0], out v) || !int.TryParse(have[2], out files)) return true;
        // Virüs tarayıcısı içinden dosya silmiş olabilir: yeniden açılır
        if (Directory.GetFiles(App, "*", SearchOption.AllDirectories).Length < files) return true;
        int order = v.CompareTo(new Version(Build.Version));
        return order < 0 || order == 0 && have[1] != Build.Id;
    }

    static void Unpack(Action<double> progress) {
        string fresh = App + ".new", old = App + ".old";
        Delete(fresh);
        Delete(old);
        try {
            Extract(fresh, progress);
            bool had = Directory.Exists(App);
            if (had) Move(App, old, true);
            try { Move(fresh, App, false); }
            catch { if (had) Move(old, App, false); throw; }
        } finally { Delete(fresh); }
    }

    static void Extract(string folder, Action<double> progress) {
        using (var data = Assembly.GetExecutingAssembly().GetManifestResourceStream("app.zip"))
        using (var zip = new ZipArchive(data, ZipArchiveMode.Read)) {
            long total = 0, done = 0;
            foreach (var e in zip.Entries) total += e.Length;
            var buf = new byte[1 << 17];
            foreach (var e in zip.Entries) {
                string path = Path.Combine(folder, e.FullName.Replace('/', '\\'));
                Directory.CreateDirectory(Path.GetDirectoryName(path));
                using (var src = e.Open()) using (var dst = File.Create(path)) {
                    int n;
                    while ((n = src.Read(buf, 0, buf.Length)) > 0) {
                        dst.Write(buf, 0, n);
                        done += n;
                        progress((double)done / total);
                    }
                }
            }
        }
    }

    /// Kapanmakta olan program veya virüs tarayıcısı klasörü kısa süre tutabilir.
    static void Move(string from, string to, bool inUse) {
        for (int i = 0; ; i++) {
            try { Directory.Move(from, to); return; }
            catch (Exception e) {
                if (!(e is IOException || e is UnauthorizedAccessException)) throw;
                if (i == 40) { if (inUse) throw new InUseException(); throw; }
                Thread.Sleep(250);
            }
        }
    }

    static void Delete(string folder) {
        try { if (Directory.Exists(folder)) Directory.Delete(folder, true); } catch (Exception) { }
    }

    /// Kullanıcının masaüstündeki exe de yeni sürüm olsun. Taşınmış veya silinmişse gerek yok: program zaten güncel.
    static void ReplaceRemembered(string self) {
        string fresh = null;
        try {
            string target = File.ReadAllText(Remembered);
            if (!File.Exists(target) || FileVersionInfo.GetVersionInfo(target).ProductName != "TranslateNX") return;
            fresh = target + ".new";
            File.Copy(self, fresh, true);
            File.Replace(fresh, target, null);
        } catch (Exception) {
            try { if (fresh != null) File.Delete(fresh); } catch (Exception) { }
        }
    }

    static void Start(string args) {
        using (var p = Process.Start(new ProcessStartInfo(Exe, args) { UseShellExecute = false, WorkingDirectory = Home }))
            AllowSetForegroundWindow(p.Id);   // yoksa pencere diğerlerinin arkasında açılabilir
    }

    [DllImport("user32.dll")]
    static extern bool AllowSetForegroundWindow(int pid);
}

/// Dosyalar açılırken görünen küçük pencere: logo, ad ve ilerleme.
class Splash : Form {
    double part;
    readonly Image logo;
    readonly float k;

    Splash() {
        using (var g = CreateGraphics()) k = g.DpiX / 96f;
        using (var s = Assembly.GetExecutingAssembly().GetManifestResourceStream("logo.png")) logo = new Bitmap(s);
        Text = "TranslateNX";
        Icon = Icon.ExtractAssociatedIcon(Application.ExecutablePath);
        FormBorderStyle = FormBorderStyle.None;
        StartPosition = FormStartPosition.CenterScreen;
        ClientSize = new Size((int)(380 * k), (int)(250 * k));
        BackColor = Color.FromArgb(0x0E, 0x0F, 0x12);
        DoubleBuffered = true;
    }

    protected override void OnPaint(PaintEventArgs e) {
        var g = e.Graphics;
        g.InterpolationMode = System.Drawing.Drawing2D.InterpolationMode.HighQualityBicubic;
        g.TextRenderingHint = System.Drawing.Text.TextRenderingHint.ClearTypeGridFit;
        float w = 150 * k, h = w * logo.Height / logo.Width, x = 40 * k, y = 206 * k, bar = ClientSize.Width - 2 * x;
        g.DrawImage(logo, (ClientSize.Width - w) / 2, 36 * k, w, h);
        using (var f = new Font("Segoe UI", 22 * k, FontStyle.Bold, GraphicsUnit.Pixel))
        using (var c = new StringFormat { Alignment = StringAlignment.Center })
            g.DrawString("TranslateNX", f, Brushes.White, new RectangleF(0, 146 * k, ClientSize.Width, 40 * k), c);
        using (var b = new SolidBrush(Color.FromArgb(0x2A, 0x2E, 0x34))) g.FillRectangle(b, x, y, bar, 4 * k);
        using (var b = new SolidBrush(Color.FromArgb(0x0A, 0x7F, 0xD0))) g.FillRectangle(b, x, y, (float)(bar * part), 4 * k);
    }

    public static void Run(Action<Action<double>> work) {
        Exception error = null;
        using (var form = new Splash()) {
            var thread = new Thread(() => {
                try { work(p => form.part = p); } catch (Exception e) { error = e; }
                form.BeginInvoke((Action)(() => { form.finished = true; form.Close(); }));
            });
            var timer = new System.Windows.Forms.Timer { Interval = 40 };
            timer.Tick += (s, e) => form.Invalidate();
            form.Shown += (s, e) => { timer.Start(); thread.Start(); };
            Application.Run(form);
            timer.Dispose();
            form.logo.Dispose();
        }
        if (error != null) System.Runtime.ExceptionServices.ExceptionDispatchInfo.Capture(error).Throw();
    }

    bool finished;

    /// Yarıda kapatılmasın (Alt+F4)
    protected override void OnFormClosing(FormClosingEventArgs e) {
        if (!finished && e.CloseReason == CloseReason.UserClosing) e.Cancel = true;
        base.OnFormClosing(e);
    }
}
