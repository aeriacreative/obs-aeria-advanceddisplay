using System;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.IO.Compression;
using System.Reflection;
using System.Windows.Forms;

namespace AeriaAdvancedDisplayInstaller
{
    static class Program
    {
        [STAThread]
        static void Main()
        {
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);
            Application.Run(new InstallerForm());
        }
    }

    public class InstallerForm : Form
    {
        private TextBox pathBox;
        private Button browseBtn;
        private Button installBtn;
        private Button closeBtn;
        private ProgressBar progressBar;
        private Label statusLabel;

        private readonly string defaultDir = Path.Combine(
            Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData),
            "obs-studio", "plugins"
        );

        public InstallerForm()
        {
            Text = "Aeria Advanced Display Installer";
            ClientSize = new Size(480, 290);
            FormBorderStyle = FormBorderStyle.FixedDialog;
            MaximizeBox = false;
            StartPosition = FormStartPosition.CenterScreen;
            BackColor = Color.FromArgb(14, 16, 21);
            ForeColor = Color.White;
            Font = new Font("Segoe UI", 9.5f);

            try
            {
                Icon = Icon.ExtractAssociatedIcon(Assembly.GetExecutingAssembly().Location);
            }
            catch { }

            var titleLabel = new Label
            {
                Text = "Aeria Advanced Display v0.4.0",
                Font = new Font("Segoe UI", 14f, FontStyle.Bold),
                ForeColor = Color.White,
                Location = new Point(24, 20),
                AutoSize = true
            };
            Controls.Add(titleLabel);

            var subLabel = new Label
            {
                Text = "OBS Studio Plugin Installer (ProgramData Format — OBS 30–33+)",
                Font = new Font("Segoe UI", 9f),
                ForeColor = Color.FromArgb(173, 181, 196),
                Location = new Point(24, 50),
                AutoSize = true
            };
            Controls.Add(subLabel);

            var destTitle = new Label
            {
                Text = "Installation Directory:",
                Font = new Font("Segoe UI", 9f, FontStyle.Bold),
                ForeColor = Color.White,
                Location = new Point(24, 92),
                AutoSize = true
            };
            Controls.Add(destTitle);

            pathBox = new TextBox
            {
                Text = defaultDir,
                Location = new Point(24, 116),
                Size = new Size(344, 26),
                BackColor = Color.FromArgb(28, 32, 42),
                ForeColor = Color.White,
                BorderStyle = BorderStyle.FixedSingle
            };
            Controls.Add(pathBox);

            browseBtn = new Button
            {
                Text = "Browse...",
                Location = new Point(376, 115),
                Size = new Size(80, 27),
                FlatStyle = FlatStyle.Flat,
                BackColor = Color.FromArgb(28, 32, 42),
                ForeColor = Color.White,
                Cursor = Cursors.Hand
            };
            browseBtn.FlatAppearance.BorderColor = Color.FromArgb(54, 62, 82);
            browseBtn.Click += OnBrowseClick;
            Controls.Add(browseBtn);

            progressBar = new ProgressBar
            {
                Location = new Point(24, 164),
                Size = new Size(432, 16),
                Style = ProgressBarStyle.Continuous,
                Minimum = 0,
                Maximum = 100,
                Value = 0
            };
            Controls.Add(progressBar);

            statusLabel = new Label
            {
                Text = "Ready to install into C:\\ProgramData\\obs-studio\\plugins\\aeria-advanceddisplay",
                Font = new Font("Segoe UI", 8.5f),
                ForeColor = Color.FromArgb(173, 181, 196),
                Location = new Point(24, 188),
                Size = new Size(432, 22)
            };
            Controls.Add(statusLabel);

            installBtn = new Button
            {
                Text = "Install Plugin",
                Location = new Point(244, 230),
                Size = new Size(124, 34),
                FlatStyle = FlatStyle.Flat,
                BackColor = Color.White,
                ForeColor = Color.Black,
                Font = new Font("Segoe UI", 9.5f, FontStyle.Bold),
                Cursor = Cursors.Hand
            };
            installBtn.FlatAppearance.BorderSize = 0;
            installBtn.Click += OnInstallClick;
            Controls.Add(installBtn);

            closeBtn = new Button
            {
                Text = "Cancel",
                Location = new Point(376, 230),
                Size = new Size(80, 34),
                FlatStyle = FlatStyle.Flat,
                BackColor = Color.FromArgb(28, 32, 42),
                ForeColor = Color.White,
                Cursor = Cursors.Hand
            };
            closeBtn.FlatAppearance.BorderColor = Color.FromArgb(54, 62, 82);
            closeBtn.Click += (s, e) => Close();
            Controls.Add(closeBtn);
        }

        private void OnBrowseClick(object sender, EventArgs e)
        {
            using (var dlg = new FolderBrowserDialog())
            {
                dlg.Description = "Select OBS Studio plugins folder (e.g. C:\\ProgramData\\obs-studio\\plugins)";
                dlg.SelectedPath = pathBox.Text;
                if (dlg.ShowDialog() == DialogResult.OK)
                {
                    pathBox.Text = dlg.SelectedPath;
                }
            }
        }

        private void OnInstallClick(object sender, EventArgs e)
        {
            if (Process.GetProcessesByName("obs64").Length > 0)
            {
                var res = MessageBox.Show(
                    "OBS Studio (obs64.exe) is currently running. Please close OBS Studio before installing so plugin files are not locked.\n\nContinue anyway?",
                    "OBS Studio Running",
                    MessageBoxButtons.YesNo,
                    MessageBoxIcon.Warning
                );
                if (res != DialogResult.Yes) return;
            }

            string targetRoot = pathBox.Text.Trim();
            if (string.IsNullOrEmpty(targetRoot))
            {
                MessageBox.Show("Please specify a valid installation directory.", "Error", MessageBoxButtons.OK, MessageBoxIcon.Error);
                return;
            }

            installBtn.Enabled = false;
            browseBtn.Enabled = false;
            progressBar.Value = 20;
            statusLabel.Text = "Preparing installation directory...";
            Application.DoEvents();

            try
            {
                Directory.CreateDirectory(targetRoot);
                string pluginTarget = Path.Combine(targetRoot, "aeria-advanceddisplay");
                if (Directory.Exists(pluginTarget))
                {
                    Directory.Delete(pluginTarget, true);
                }

                progressBar.Value = 50;
                statusLabel.Text = "Extracting plugin files...";
                Application.DoEvents();

                using (Stream resStream = Assembly.GetExecutingAssembly().GetManifestResourceStream("payload.zip"))
                {
                    if (resStream == null)
                    {
                        throw new InvalidOperationException("Embedded plugin payload not found.");
                    }

                    using (var archive = new ZipArchive(resStream, ZipArchiveMode.Read))
                    {
                        foreach (var entry in archive.Entries)
                        {
                            string destPath = Path.GetFullPath(Path.Combine(targetRoot, entry.FullName));
                            if (!destPath.StartsWith(Path.GetFullPath(targetRoot), StringComparison.OrdinalIgnoreCase))
                            {
                                continue;
                            }

                            if (string.IsNullOrEmpty(entry.Name))
                            {
                                Directory.CreateDirectory(destPath);
                            }
                            else
                            {
                                Directory.CreateDirectory(Path.GetDirectoryName(destPath));
                                entry.ExtractToFile(destPath, true);
                            }
                        }
                    }
                }

                progressBar.Value = 100;
                statusLabel.ForeColor = Color.FromArgb(0, 230, 118);
                statusLabel.Text = "Installation complete! Open OBS Studio -> Tools -> Advanced Display.";
                closeBtn.Text = "Finish";

                MessageBox.Show(
                    "Aeria Advanced Display v0.4.0 has been installed successfully!\n\nLocation: " + pluginTarget + "\n\nLaunch OBS Studio and open Tools -> Advanced Display.",
                    "Installation Complete",
                    MessageBoxButtons.OK,
                    MessageBoxIcon.Information
                );
            }
            catch (Exception ex)
            {
                progressBar.Value = 0;
                statusLabel.ForeColor = Color.FromArgb(255, 82, 82);
                statusLabel.Text = "Installation failed: " + ex.Message;
                installBtn.Enabled = true;
                browseBtn.Enabled = true;
                MessageBox.Show("Installation failed:\n" + ex.Message, "Error", MessageBoxButtons.OK, MessageBoxIcon.Error);
            }
        }
    }
}
