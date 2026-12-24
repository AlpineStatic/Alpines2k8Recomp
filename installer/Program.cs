using System;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Linq;
using System.Security.Principal;
using System.Threading.Tasks;
using System.Windows.Forms;

namespace Alpine.RecompSetup
{
    internal static class Program
    {
        [STAThread]
        private static int Main(string[] args)
        {
            AppContext.SetSwitch("Switch.System.IO.UseLegacyPathHandling", false);
            AppContext.SetSwitch("Switch.System.IO.BlockLongPaths", false);

            string Value(string key)
            {
                int i = Array.IndexOf(args, key);
                return i >= 0 && i + 1 < args.Length ? args[i + 1] : "";
            }

            string iso = Value("--iso");
            string dest = Value("--dest");
            string action = Value("--action");
            bool noShortcuts = args.Contains("--no-shortcuts");
            string previewPath = Value("--render-preview");

            if (previewPath.Length > 0)
            {
                try
                {
                    Application.EnableVisualStyles();
                    Application.SetCompatibleTextRenderingDefault(false);
                    using (var window = new SetupWindow(iso, dest, "", noShortcuts, previewPath))
                    {
                        Application.Run(window);
                    }
                    return 0;
                }
                catch (Exception error)
                {
                    Console.Error.WriteLine(error.ToString());
                    return 1;
                }
            }

            if (args.Contains("--quiet"))
            {
                try
                {
                    if (action != "install" && action != "uninstall")
                        throw new IOException("Quiet setup requires --action install or uninstall.");

                    string targetDest = dest.Length > 0 ? dest : Engine.DefaultInstallFolder();
                    InstallResult result;
                    if (action == "uninstall")
                    {
                        result = Engine.Uninstall(targetDest, msg => Console.WriteLine(msg));
                    }
                    else
                    {
                        if (iso.Length == 0)
                            throw new IOException("Quiet install requires --iso <path>.");
                        result = Engine.Install(iso, targetDest, !noShortcuts, msg => Console.WriteLine(msg));
                    }

                    Console.WriteLine(result.Status);
                    return 0;
                }
                catch (Exception error)
                {
                    Console.Error.WriteLine(error.Message);
                    return 1;
                }
            }

            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);
            using (var window = new SetupWindow(iso, dest, action, noShortcuts, ""))
            {
                Application.Run(window);
            }
            return 0;
        }
    }

    internal sealed class SetupWindow : Form
    {
        private readonly TextBox _isoBox = new TextBox();
        private readonly TextBox _destBox = new TextBox();
        private readonly Button _browseIso = new Button();
        private readonly Button _browseDest = new Button();
        private readonly Button _install = new Button();
        private readonly Button _uninstall = new Button();
        private readonly Button _licenses = new Button();
        private readonly Label _status = new Label();
        private readonly Image _forest;
        private readonly Icon? _appIcon;
        private readonly string _autoAction;
        private readonly bool _noShortcuts;
        private readonly string _previewPath;
        private bool _busy;
        private bool _sourceValid;
        private int _validationSeq;

        public SetupWindow(string iso, string dest, string action, bool noShortcuts, string previewPath)
        {
            _autoAction = action;
            _noShortcuts = noShortcuts;
            _previewPath = previewPath;

            AutoScaleMode = AutoScaleMode.Dpi;
            Text = "Alpines2k8Recomp Installer";
            ClientSize = new Size(1000, 528);
            Font = new Font("Segoe UI", 14);
            BackColor = Color.FromArgb(10, 39, 30);
            DoubleBuffered = true;
            FormBorderStyle = FormBorderStyle.FixedDialog;
            MaximizeBox = false;
            AllowDrop = true;

            if (_previewPath.Length > 0)
            {
                StartPosition = FormStartPosition.Manual;
                Location = new Point(-32000, -32000);
                ShowInTaskbar = false;
                Opacity = 0;
            }
            else
            {
                StartPosition = FormStartPosition.CenterScreen;
            }

            using (var bgStream = typeof(Engine).Assembly.GetManifestResourceStream("Alpine.ForestBackground")
                ?? throw new IOException("The setup background is missing."))
            using (var original = Image.FromStream(bgStream))
            {
                _forest = new Bitmap(original);
            }

            using (var iconStream = typeof(Engine).Assembly.GetManifestResourceStream("Alpine.Icon"))
            {
                if (iconStream != null)
                {
                    _appIcon = new Icon(iconStream);
                    Icon = _appIcon;
                }
            }

            var cream = Color.FromArgb(243, 237, 216);
            var ink = cream;
            var green = Color.FromArgb(13, 43, 34);

            Label Copy(string text, Rectangle box, Font font)
            {
                var label = new Label
                {
                    Text = text,
                    Bounds = box,
                    Font = font,
                    ForeColor = ink,
                    BackColor = Color.Transparent,
                    TextAlign = ContentAlignment.MiddleCenter
                };
                Controls.Add(label);
                return label;
            }

            void StyleBox(TextBox box, int x, int y, int w, int h)
            {
                box.SetBounds(x, y, w, h);
                box.AutoSize = false;
                box.ReadOnly = true;
                box.Font = new Font("Segoe UI", 13.5f);
                box.BackColor = green;
                box.ForeColor = ink;
                box.BorderStyle = BorderStyle.FixedSingle;
            }

            void StyleButton(Button button, string text, Rectangle box, bool primary = false)
            {
                button.Text = text;
                button.Bounds = box;
                button.Font = new Font("Segoe UI", 15.5f, FontStyle.Bold);
                button.FlatStyle = FlatStyle.Flat;
                button.FlatAppearance.BorderSize = 1;
                button.FlatAppearance.BorderColor = cream;
                button.BackColor = primary ? cream : green;
                button.ForeColor = primary ? green : ink;
                button.UseVisualStyleBackColor = false;
                button.FlatAppearance.MouseOverBackColor = primary ? Color.White : Color.FromArgb(31, 63, 49);
                button.TextAlign = ContentAlignment.MiddleCenter;
                button.EnabledChanged += (_, __) =>
                {
                    button.BackColor = button.Enabled ? (primary ? cream : green) : cream;
                    button.ForeColor = button.Enabled ? (primary ? green : ink) : green;
                };
            }

            Copy("Alpines 2K8 Recomp Installer", new Rectangle(60, 26, 880, 64), new Font("Georgia", 30, FontStyle.Bold));

            Copy("All-Pro Football 2K8 ISO (Xbox 360, USA)", new Rectangle(140, 102, 720, 26), new Font("Segoe UI", 14, FontStyle.Regular));
            StyleBox(_isoBox, 140, 131, 570, 38);
            StyleButton(_browseIso, "Browse", new Rectangle(725, 129, 135, 42));
            _browseIso.Click += (_, __) => PickIso();
            Controls.Add(_isoBox);
            Controls.Add(_browseIso);

            Copy("Install folder", new Rectangle(140, 178, 720, 26), new Font("Segoe UI", 14, FontStyle.Regular));
            StyleBox(_destBox, 140, 207, 570, 38);
            StyleButton(_browseDest, "Browse", new Rectangle(725, 205, 135, 42));
            _browseDest.Click += (_, __) => PickDestination();
            Controls.Add(_destBox);
            Controls.Add(_browseDest);

            StyleButton(_install, "Install", new Rectangle(140, 268, 220, 52), true);
            StyleButton(_uninstall, "Uninstall", new Rectangle(390, 268, 220, 52));
            StyleButton(_licenses, "Licenses", new Rectangle(640, 268, 220, 52));
            _install.Click += (_, __) => RunActionAsync("install");
            _uninstall.Click += (_, __) => RunActionAsync("uninstall");
            _licenses.Click += (_, __) => ShowLicenses();
            Controls.Add(_install);
            Controls.Add(_uninstall);
            Controls.Add(_licenses);

            _status.SetBounds(110, 338, 780, 36);
            _status.AutoEllipsis = true;
            _status.BackColor = green;
            _status.Padding = new Padding(8, 0, 8, 0);
            _status.ForeColor = ink;
            _status.Font = new Font("Segoe UI", 13.5f, FontStyle.Regular);
            _status.TextAlign = ContentAlignment.MiddleCenter;
            Controls.Add(_status);

            _destBox.Text = dest.Length > 0 ? dest : Engine.DefaultInstallFolder();
            _isoBox.Text = iso;

            DragEnter += (_, e) =>
            {
                if (e.Data != null && e.Data.GetDataPresent(DataFormats.FileDrop))
                    e.Effect = DragDropEffects.Copy;
            };
            DragDrop += (_, e) =>
            {
                if (_busy || e.Data == null)
                    return;
                string[]? dropped = e.Data.GetData(DataFormats.FileDrop) as string[];
                if (dropped != null && dropped.Length > 0)
                {
                    _isoBox.Text = dropped[0];
                    ValidateSourceAsync();
                }
            };

            AcceptButton = _install;
            RefreshButtons();

            if (_previewPath.Length > 0)
            {
                _status.Text = _isoBox.Text.Length > 0
                    ? "Verified Xbox 360 USA ISO (3.64 GB to extract). Click Install."
                    : "Choose your All-Pro Football 2K8 Xbox 360 ISO with Browse or drag it here.";
                _sourceValid = _isoBox.Text.Length > 0;
                RefreshButtons();
                Shown += (_, __) => BeginInvoke(new Action(SavePreviewAndClose));
            }
            else if (_isoBox.Text.Length > 0)
            {
                _status.Text = "Checking disc source...";
                Shown += (_, __) => BeginInvoke(new Action(() =>
                {
                    if (_autoAction == "install" || _autoAction == "uninstall")
                        RunActionAsync(_autoAction);
                    else
                        ValidateSourceAsync();
                }));
            }
            else
            {
                _status.Text = "Choose your All-Pro Football 2K8 Xbox 360 ISO with Browse or drag it here.";
                Shown += (_, __) =>
                {
                    if (_autoAction == "uninstall")
                        BeginInvoke(new Action(() => RunActionAsync("uninstall")));
                };
            }
        }

        protected override bool ShowWithoutActivation => !string.IsNullOrEmpty(_previewPath);

        protected override CreateParams CreateParams
        {
            get
            {
                CreateParams cp = base.CreateParams;
                if (!string.IsNullOrEmpty(_previewPath))
                {
                    const int WsExToolWindow = 0x00000080;
                    const int WsExNoActivate = 0x08000000;
                    cp.ExStyle |= WsExToolWindow | WsExNoActivate;
                }
                return cp;
            }
        }

        protected override void OnPaintBackground(PaintEventArgs e)
        {
            if (_forest == null)
            {
                base.OnPaintBackground(e);
                return;
            }
            float sourceHeight = ClientSize.Height * (float)_forest.Width / ClientSize.Width;
            e.Graphics.DrawImage(
                _forest,
                ClientRectangle,
                new RectangleF(0, _forest.Height - sourceHeight, _forest.Width, sourceHeight),
                GraphicsUnit.Pixel);
        }

        protected override void Dispose(bool disposing)
        {
            if (disposing)
            {
                BackgroundImage = null;
                _forest?.Dispose();
                _appIcon?.Dispose();
            }
            base.Dispose(disposing);
        }

        private void SavePreviewAndClose()
        {
            try
            {
                string? dir = Path.GetDirectoryName(_previewPath);
                if (!string.IsNullOrEmpty(dir))
                    Directory.CreateDirectory(dir);

                Refresh();
                using (var bmp = new Bitmap(ClientSize.Width, ClientSize.Height))
                {
                    using (Graphics g = Graphics.FromImage(bmp))
                    {
                        var pe = new PaintEventArgs(g, ClientRectangle);
                        OnPaintBackground(pe);
                        g.TranslateTransform(0, 0);
                        foreach (Control c in Controls)
                        {
                            if (c is Label && c.BackColor == Color.Transparent)
                            {
                                using (var textBrush = new SolidBrush(c.ForeColor))
                                using (var sf = new StringFormat { Alignment = StringAlignment.Center, LineAlignment = StringAlignment.Center })
                                {
                                    g.TextRenderingHint = System.Drawing.Text.TextRenderingHint.ClearTypeGridFit;
                                    g.DrawString(c.Text, c.Font, textBrush, c.Bounds, sf);
                                }
                            }
                            else
                            {
                                using (var cbmp = new Bitmap(c.Width, c.Height))
                                {
                                    c.DrawToBitmap(cbmp, new Rectangle(0, 0, c.Width, c.Height));
                                    g.DrawImageUnscaled(cbmp, c.Location);
                                }
                            }
                        }
                    }
                    bmp.Save(_previewPath, ImageFormat.Png);
                }
            }
            finally
            {
                Close();
            }
        }

        private void PickIso()
        {
            using (var dialog = new OpenFileDialog
            {
                Title = "Choose All-Pro Football 2K8 Xbox 360 ISO or default.xex",
                Filter = "Xbox 360 ISO or default.xex|*.iso;default.xex|Xbox 360 ISO (*.iso)|*.iso|Extracted Disc (default.xex)|default.xex",
                CheckFileExists = true
            })
            {
                if (dialog.ShowDialog(this) == DialogResult.OK)
                {
                    _isoBox.Text = dialog.FileName;
                    ValidateSourceAsync();
                }
            }
        }

        private void PickDestination()
        {
            using (var dialog = new FolderBrowserDialog
            {
                Description = "Choose install folder for Alpines2k8Recomp",
                SelectedPath = Directory.Exists(_destBox.Text) ? _destBox.Text : Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
                ShowNewFolderButton = true
            })
            {
                if (dialog.ShowDialog(this) == DialogResult.OK)
                {
                    _destBox.Text = dialog.SelectedPath;
                    RefreshButtons();
                }
            }
        }

        private void ShowLicenses()
        {
            try
            {
                using (var viewer = new Form
                {
                    Text = "Alpines2k8Recomp Installer licenses",
                    ClientSize = new Size(720, 500),
                    StartPosition = FormStartPosition.CenterParent
                })
                {
                    viewer.Controls.Add(new TextBox
                    {
                        Text = Engine.LicenseText(),
                        ReadOnly = true,
                        Multiline = true,
                        ScrollBars = ScrollBars.Vertical,
                        Dock = DockStyle.Fill,
                        Font = new Font("Segoe UI", 10),
                        BackColor = Color.White
                    });
                    viewer.ShowDialog(this);
                }
            }
            catch (Exception error)
            {
                MessageBox.Show(this, error.Message, Text, MessageBoxButtons.OK, MessageBoxIcon.Error);
            }
        }

        private void RefreshButtons()
        {
            _browseIso.Enabled = !_busy;
            _browseDest.Enabled = !_busy;
            _licenses.Enabled = !_busy;
            _install.Enabled = !_busy && _sourceValid && _destBox.Text.Length > 0;
            _uninstall.Enabled = !_busy && Engine.CanUninstall(_destBox.Text);
        }

        private void ValidateSourceAsync()
        {
            int seq = ++_validationSeq;
            string sourcePath = _isoBox.Text;
            _sourceValid = false;
            RefreshButtons();

            if (sourcePath.Length == 0)
            {
                _status.Text = "Choose your All-Pro Football 2K8 Xbox 360 ISO with Browse or drag it here.";
                return;
            }

            _status.Text = "Verifying Xbox 360 disc source...";
            Task.Run(() =>
            {
                try
                {
                    DiscSource valid = Engine.ValidateSource(sourcePath);
                    PostUi(() =>
                    {
                        if (seq != _validationSeq || _busy)
                            return;
                        _sourceValid = true;
                        _status.Text = valid.Summary;
                        RefreshButtons();
                    });
                }
                catch (Exception error)
                {
                    PostUi(() =>
                    {
                        if (seq != _validationSeq || _busy)
                            return;
                        _sourceValid = false;
                        _status.Text = error.Message;
                        RefreshButtons();
                    });
                }
            });
        }

        private void RunActionAsync(string action)
        {
            if (_busy)
                return;

            _busy = true;
            UseWaitCursor = true;
            RefreshButtons();

            string sourcePath = _isoBox.Text;
            string destPath = _destBox.Text;

            Task.Run(() =>
            {
                try
                {
                    InstallResult result = action == "uninstall"
                        ? Engine.Uninstall(destPath, msg => PostUi(() => _status.Text = msg))
                        : Engine.Install(sourcePath, destPath, !_noShortcuts, msg => PostUi(() => _status.Text = msg));

                    PostUi(() =>
                    {
                        _status.Text = result.Status;
                        MessageBox.Show(this, result.Status, Text, MessageBoxButtons.OK, MessageBoxIcon.Information);
                    });
                }
                catch (UnauthorizedAccessException)
                {
                    PostUi(() => HandleElevation(sourcePath, destPath, action));
                }
                catch (Exception error)
                {
                    PostUi(() =>
                    {
                        _status.Text = error.Message;
                        MessageBox.Show(this, error.Message, Text, MessageBoxButtons.OK, MessageBoxIcon.Error);
                    });
                }
                finally
                {
                    PostUi(() =>
                    {
                        _busy = false;
                        UseWaitCursor = false;
                        RefreshButtons();
                    });
                }
            });
        }

        private void HandleElevation(string sourcePath, string destPath, string action)
        {
            if (new WindowsPrincipal(WindowsIdentity.GetCurrent()).IsInRole(WindowsBuiltInRole.Administrator))
            {
                MessageBox.Show(this, "Windows denied access to the install folder.", Text, MessageBoxButtons.OK, MessageBoxIcon.Error);
                return;
            }

            try
            {
                string extra = _noShortcuts ? " --no-shortcuts" : "";
                string args = "--iso \"" + sourcePath + "\" --dest \"" + destPath + "\" --action " + action + extra;
                Process.Start(new ProcessStartInfo(typeof(Engine).Assembly.Location, args)
                {
                    UseShellExecute = true,
                    Verb = "runas"
                });
                Close();
            }
            catch (System.ComponentModel.Win32Exception error)
            {
                _status.Text = error.NativeErrorCode == 1223
                    ? "Installation cancelled. No permission was granted."
                    : error.Message;
            }
        }

        private void PostUi(Action action)
        {
            if (IsDisposed || !IsHandleCreated)
                return;
            try
            {
                BeginInvoke(action);
            }
            catch (ObjectDisposedException) { }
            catch (InvalidOperationException) { }
        }
    }
}
