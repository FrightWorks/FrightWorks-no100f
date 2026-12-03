using System.Runtime.InteropServices;
using System.Diagnostics;
using System.Text.Json;
using System.Text.RegularExpressions;
using Avalonia;
using Avalonia.Automation;
using Avalonia.Automation.Peers;
using Avalonia.Controls;
using Avalonia.Headless;
using Avalonia.Input;
using Avalonia.LogicalTree;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using FrightWorks;
using Rectangle = System.Drawing.Rectangle;

// Layout regression checks for the launcher, on its real window and pages, without a screen (Avalonia's headless
// platform drawn with Skia, the same renderer as on screen). Windows and Linux. Writes page screenshots to the output
// directory; never starts the game or touches the player's files (a disposable portable fixture).
static class LauncherLayoutTests
{
    static int checks;

    static void Check(bool condition, string message)
    {
        checks++;
        if (!condition) throw new InvalidOperationException(message);
    }

    static IEnumerable<Visual> Descendants(Visual v) => v.GetVisualDescendants();

    // Every text on a menu: its notes and its rows' names.
    static List<string> Texts(Visual v) => Descendants(v).OfType<TextBlock>().Select(t => t.Text ?? "")
        .Concat(Descendants(v).OfType<MenuRow>().Select(r => r.Label)).ToList();

    // Picks a value the way the player does (a committed choice).
    static void Pick(ChoiceRow row, string item)
    {
        int index = row.Items.IndexOf(item);
        if (index < 0) throw new InvalidOperationException($"{row.Label} has no '{item}'");
        row.CommitSelection(index);
    }

    static void Pump()
    {
        Dispatcher.UIThread.RunJobs();
        AvaloniaHeadlessPlatform.ForceRenderTimerTick();
        Dispatcher.UIThread.RunJobs();
    }

    // Simulated monitor layouts: the same cases and expected text as the game's wiicompiled/runtime/tests/monitor_labels_tests.cpp.
    static void CheckMonitorLabels()
    {
        (string, Rectangle, bool) M(string name, int x, int y, int w, int h, bool primary = false) => (name, new Rectangle(x, y, w, h), primary);
        void Case(string name, (string, Rectangle, bool)[] layout, params string[] expected)
        {
            var got = Monitors.Labels(layout.ToList());
            Check(got.SequenceEqual(expected), $"Monitor labels, {name}: {string.Join(" | ", got)}");
        }
        Case("no clash: names and places differ",
            new[] { M("XB271HU", 0, 0, 2560, 1440, true), M("G215HV", 640, -1080, 1920, 1080), M("VS248", 2560, 0, 1920, 1080), M("VS248", 2560, -1080, 1920, 1080) },
            "XB271HU (2560x1440, main)", "G215HV (1920x1080, above)", "VS248 (1920x1080, right)", "VS248 (1920x1080, above right)");
        Case("two matching to the right: numbered left to right, whatever the list order",
            new[] { M("Main", 0, 0, 2560, 1440, true), M("VS248", 4480, 0, 1920, 1080), M("VS248", 2560, 0, 1920, 1080) },
            "Main (2560x1440, main)", "VS248 (1920x1080, right 2)", "VS248 (1920x1080, right 1)");
        Case("same left edge: numbered top to bottom",
            new[] { M("Main", 0, 0, 2560, 1440, true), M("VS248", 2560, 980, 1920, 1080), M("VS248", 2560, -100, 1920, 1080) },
            "Main (2560x1440, main)", "VS248 (1920x1080, right 2)", "VS248 (1920x1080, right 1)");
        Case("each clash counts on its own",
            new[] { M("Main", 0, 0, 2560, 1440, true), M("VS248", -1920, 0, 1920, 1080), M("VS248", -3840, 0, 1920, 1080), M("VS248", 2560, 0, 1920, 1080), M("VS248", 4480, 0, 1920, 1080) },
            "Main (2560x1440, main)", "VS248 (1920x1080, left 2)", "VS248 (1920x1080, left 1)", "VS248 (1920x1080, right 1)", "VS248 (1920x1080, right 2)");
        Case("same place but another size or name: no number",
            new[] { M("Main", 0, 0, 2560, 1440, true), M("VS248", 2560, 0, 1920, 1080), M("VS248", 4480, 0, 1280, 1024), M("G215HV", 5760, 0, 1920, 1080) },
            "Main (2560x1440, main)", "VS248 (1920x1080, right)", "VS248 (1280x1024, right)", "G215HV (1920x1080, right)");
        Case("below and above left",
            new[] { M("Main", 0, 0, 2560, 1440, true), M("VS248", 0, 1440, 1920, 1080), M("VS248", -1920, -1080, 1920, 1080) },
            "Main (2560x1440, main)", "VS248 (1920x1080, below)", "VS248 (1920x1080, above left)");
        Case("overlapping the main monitor: no place word, number only on a clash",
            new[] { M("Main", 0, 0, 2560, 1440, true), M("VS248", 100, 100, 1920, 1080), M("VS248", 200, 100, 1920, 1080), M("G215HV", 300, 100, 1920, 1080) },
            "Main (2560x1440, main)", "VS248 (1920x1080, 1)", "VS248 (1920x1080, 2)", "G215HV (1920x1080)");
    }

    // First-start import from Documents: no folder name is known, every folder directly inside Documents is checked
    // for a Config.toml that is this game's. Other WiiCompiled games' folders are not offered, nothing is moved,
    // and Extras > Folders (Describe) reads the same folder.
    static void CheckDocumentsImport(string output)
    {
        string documents = Path.Combine(output, "documents-" + Guid.NewGuid().ToString("N"));
        try
        {
            string Folder(string name, string? config)
            {
                var dir = Path.Combine(documents, name);
                Directory.CreateDirectory(dir);
                if (config != null) File.WriteAllText(Path.Combine(dir, "Config.toml"), config);
                return dir;
            }
            const string ours = "# FrightWorks: Night of 100 Frights user configuration\n[paths]\ndvd_root = 'Disc/DATA'\n";
            Check(DataImport.InDocuments(Path.Combine(documents, "missing")).Count == 0, "A Documents folder that is not there found something");
            Folder("Some Other WiiCompiled Game", "# Another game\n[video]\nmsaa = 4\n");
            Folder("Empty folder", null);
            Folder("Config in a subfolder only", null);
            Folder(Path.Combine("Config in a subfolder only", "inner"), ours);
            File.WriteAllText(Path.Combine(documents, "Config.toml"), ours);  // a file in Documents itself is not a folder to offer
            Check(DataImport.InDocuments(documents).Count == 0, "Folders that aren't this game's were offered");

            var disc = Path.Combine(Folder("Old data under any name", ours), "Disc", "DATA", "sys");
            Directory.CreateDirectory(disc);
            File.WriteAllText(Path.Combine(disc, "boot.bin"), "x");
            var found = DataImport.InDocuments(documents);
            Check(found.Count == 1, $"Expected the one folder with this game's Config.toml, found {found.Count}");
            var oldData = Path.Combine(documents, "Old data under any name");
            Check(found[0].UserData == oldData && found[0].Name == oldData, "The found folder isn't the one with the Config.toml");
            Check(found[0].Disc == Path.GetFullPath(Path.Combine(oldData, "Disc", "DATA")), $"dvd_root wasn't resolved against that folder: {found[0].Disc}");

            // A Config.toml that merely mentions the game is offered too (the offer only asks).
            Folder("Mentions Scooby", "# my notes about Scooby\n");
            Check(DataImport.InDocuments(documents).Count == 2, "A Config.toml that mentions Scooby wasn't offered");

            // Nothing was moved, renamed or changed.
            Check(Directory.Exists(oldData) && File.ReadAllText(Path.Combine(oldData, "Config.toml")) == ours &&
                  Directory.Exists(Path.Combine(documents, "Some Other WiiCompiled Game")), "A Documents folder was moved or changed");

            // Extras > Folders needs no name either: picking that folder gives the same source.
            var picked = DataImport.Describe(oldData);
            Check(picked != null && picked.UserData == oldData && picked.Disc == found[0].Disc, "Extras > Folders didn't read the Documents folder");
            Check(DataImport.Describe(Path.Combine(documents, "Empty folder")) == null, "Describe accepted a folder with no Config.toml");
        }
        finally
        {
            try { Directory.Delete(documents, true); } catch (Exception) { }
        }
    }

    // Texture pack folders: the game's order is the names' order; Reorder numbers them 10-, 20-, ... (three digits past
    // nine), keeps a pack's "disabled" file and its known name, and puts every name back when a rename fails.
    static void CheckPackOrder(string output)
    {
        string userData = Path.Combine(output, "packs-" + Guid.NewGuid().ToString("N"));
        try
        {
            string dir = TexturePacks.Dir(userData);
            void Pack(string name, bool off = false)
            {
                Directory.CreateDirectory(Path.Combine(dir, name));
                File.WriteAllText(Path.Combine(dir, name, "t.png"), "x");
                if (off) File.WriteAllText(Path.Combine(dir, name, "disabled"), "");
            }
            string Names() => string.Join(",", TexturePacks.List(userData).Select(i => i.Folder));
            Check(TexturePacks.List(userData).Count == 0, "A missing texture_packs folder listed packs");
            Pack("50-scoobyhd"); Pack("40-menu", off: true); Pack("Mine"); Pack("~2-left");
            var list = TexturePacks.List(userData);
            Check(Names() == "40-menu,50-scoobyhd,Mine,~2-left", "Packs not in the game's (ordinal) order: " + Names());
            Check(list[0].Known?.Name == "Menu pack" && !list[0].Enabled && list[1].Known?.Name == "Scooby-HD" && list[1].Enabled &&
                  list[2].Known == null && list[2].Name == "Mine" && list[3].Name == "left", "Pack names, known packs or switches read wrong");
            TexturePacks.Reorder(userData, new[] { "Mine", "50-scoobyhd", "~2-left", "40-menu" });
            Check(Names() == "10-Mine,20-scoobyhd,30-left,40-menu", "Reorder gave " + Names());
            list = TexturePacks.List(userData);
            Check(list[1].Known?.Name == "Scooby-HD" && list[3].Known?.Name == "Menu pack" && !list[3].Enabled, "A renumbered pack lost its name or switch");
            for (int i = 0; i < 8; i++) Pack($"extra{i}");
            TexturePacks.Reorder(userData, TexturePacks.List(userData).Select(i => i.Folder).Reverse().ToList());
            var many = TexturePacks.List(userData).Select(i => i.Folder).ToList();
            Check(many.Count == 12 && many[0] == "010-extra7" && many[11] == "120-Mine", "Twelve packs weren't numbered in three digits: " + string.Join(",", many));
            // The Xbox textures from their old folder become a pack, last (999-xbox), named as such; a second move does nothing.
            string legacy = XboxTextures.LegacyDir(userData);
            Directory.CreateDirectory(legacy);
            File.WriteAllText(Path.Combine(legacy, "tex1_8x8_0123456789abcdef_14.png"), "x");
            Check(XboxTextures.Dir(userData) == legacy && XboxTextures.Count(userData) == 1, "The Xbox textures' old folder isn't found");
            Check(XboxTextures.MoveToPacks(userData) && !Directory.Exists(legacy) && !XboxTextures.MoveToPacks(userData), "The Xbox textures weren't moved into the packs once");
            var withXbox = TexturePacks.List(userData);
            Check(withXbox.Count == 13 && withXbox.Count(i => i.Name == "Xbox textures") == 1 && withXbox.Single(i => i.Name == "Xbox textures").Folder == "999-xbox" &&
                  XboxTextures.Count(userData) == 1, "The moved Xbox textures aren't the pack 999-xbox: " + Names());
            TexturePacks.Reorder(userData, withXbox.Select(i => i.Folder).Reverse().ToList());
            Check(XboxTextures.Dir(userData).EndsWith(Path.DirectorySeparatorChar + "010-xbox") && TexturePacks.List(userData)[0].Name == "Xbox textures",
                  "A renumbered Xbox pack isn't found: " + Names());
            XboxTextures.Remove(userData);
            Check(!TexturePacks.List(userData).Any(i => i.Name == "Xbox textures") && XboxTextures.Count(userData) == 0, "Removing the Xbox textures left the pack");
            var now = TexturePacks.List(userData);
            TexturePacks.Reorder(userData, many.Select(m => now.Single(i => TexturePacks.BaseName(i.Folder) == TexturePacks.BaseName(m)).Folder).ToList());
            Check(TexturePacks.List(userData).Select(i => i.Folder).SequenceEqual(many), "The packs' order wasn't put back: " + Names());
            if (OperatingSystem.IsWindows())
            {
                // A file in use stops a folder rename on Windows (the game running): nothing may stay half renamed.
                string before = Names();
                using (File.Open(Path.Combine(dir, many[5], "t.png"), FileMode.Open, FileAccess.Read, FileShare.None))
                {
                    bool failed = false;
                    try { TexturePacks.Reorder(userData, many.AsEnumerable().Reverse().ToList()); }
                    catch (IOException) { failed = true; }
                    catch (UnauthorizedAccessException) { failed = true; }
                    Check(failed, "Reordering around a file in use didn't fail");
                }
                Check(Names() == before, "A failed reorder left names changed: " + Names());
            }
        }
        finally
        {
            try { Directory.Delete(userData, true); } catch (Exception) { }
        }
    }

    // Frame interpolation is Off and locked at 30 fps, changeable at 60; changing the frame rate saves it as off. Leaves
    // the config as it found it, and pictures of both states in the output folder.
    static void CheckInterpolationLock(MainWindow window, string fixture, string game, string config, string output)
    {
        string? Saved(string key) => new GameConfig(config).Get("video", key);
        // Searched on every page (only the open one is in the visual tree).
        ChoiceRow Box(MainWindow w, string item) => w.boards["settings"].Pages.SelectMany(p => p.GetLogicalDescendants()).OfType<ChoiceRow>().Single(c => c.Items.Contains(item));
        void Open(MainWindow w)
        {
            w.boards["settings"].SelectTab(1);  // Graphics: the row and its note
            w.ShowBoard("settings");
            Pump();
        }
        void Shot(MainWindow w, string name)
        {
            w.boards["settings"].Scroller.ScrollToEnd();  // the row and its note
            Pump();
            w.SaveShot(Path.Combine(output, name));
        }
        void Expect(MainWindow w, string state, bool enabled, string shown)
        {
            var box = Box(w, "120 FPS");
            Check(box.IsEnabled == enabled, $"Frame interpolation, {state}: enabled = {box.IsEnabled}");
            Check((string)box.SelectedItem! == shown, $"Frame interpolation, {state}: shows {box.SelectedItem}");
        }
        string before = File.ReadAllText(config);

        Open(window);
        var frameRate = Box(window, "60 fps");
        var interpolation = Box(window, "120 FPS");
        var resolution = Box(window, "4x (1920p)");
        Check(Saved("fps60") == null && Saved("frame_interpolation_fps") == null, "The fixture starts with neither key");
        Expect(window, "no frame rate saved", enabled: false, "Off");
        Check(Saved("frame_interpolation_fps") == null, "Showing the locked row saved a value");
        Shot(window, "interpolation-30fps.png");

        Pick(frameRate, "60 fps");
        Pump();
        Expect(window, "60 fps", enabled: true, "Off");
        Check(Saved("fps60") == "true" && Saved("frame_interpolation_fps") == "0", "Going to 60 fps didn't save fps60 and interpolation off");
        Shot(window, "interpolation-60fps.png");

        Pick(interpolation, "120 FPS");
        Pump();
        Check(Saved("frame_interpolation_fps") == "120", "120 FPS wasn't saved at 60 fps");
        Check(!resolution.Items.Contains("8x (3840p)"), "120 FPS still offers 8x");
        Shot(window, "interpolation-60fps-120.png");

        Pick(frameRate, "30 fps (original)");
        Pump();
        Expect(window, "back at 30 fps", enabled: false, "Off");
        Check(Saved("fps60") == "false" && Saved("frame_interpolation_fps") == "0", "Going to 30 fps didn't save interpolation off");
        Check(resolution.Items.Contains("8x (3840p)"), "Interpolation is off at 30 fps but 8x is still not offered");

        Pick(frameRate, "60 fps");
        Pump();
        Expect(window, "60 fps again", enabled: true, "Off");
        Check(Saved("frame_interpolation_fps") == "0", "The old choice came back at 60 fps");

        // Config.toml edited by hand (or left by an older version): asks for it at 30 fps. Shown off and not rewritten,
        // the resolution stays what it says, and going to 60 fps gives the Off that was on show.
        File.WriteAllText(config, "[video]\nfps60 = false\nframe_interpolation_fps = 120\nresolution_multiplier = 8\n");
        var handEdited = new MainWindow(null, new DataPaths(fixture, game), enableServices: false);
        handEdited.Show();
        Pump();
        Open(handEdited);
        Expect(handEdited, "asked for at 30 fps by hand", enabled: false, "Off");
        Check((string)Box(handEdited, "4x (1920p)").SelectedItem! == "8x (3840p)", "Resolution capped for an interpolation that is off");
        Check(Saved("frame_interpolation_fps") == "120", "Opening the launcher rewrote the saved value");
        Pick(Box(handEdited, "60 fps"), "60 fps");
        Pump();
        Expect(handEdited, "hand edit, then 60 fps", enabled: true, "Off");
        Check(Saved("frame_interpolation_fps") == "0" && Saved("resolution_multiplier") == "8", "The hand-edited value came back at 60 fps");
        handEdited.Close();
        Pump();

        // At 60 fps a saved choice still shows and can be changed, and caps the resolution as before.
        File.WriteAllText(config, "[video]\nfps60 = true\nframe_interpolation_fps = 240\nresolution_multiplier = 8\n");
        var chosen = new MainWindow(null, new DataPaths(fixture, game), enableServices: false);
        chosen.Show();
        Pump();
        Open(chosen);
        Expect(chosen, "saved at 60 fps", enabled: true, "180 FPS");
        Check((string)Box(chosen, "4x (1920p)").SelectedItem! == "4x (1920p)", "Resolution not capped at 180 FPS");
        chosen.Close();
        Pump();

        Pick(frameRate, "30 fps (original)");  // this window's own boxes, as the file below says
        File.WriteAllText(config, before);
        window.boards["settings"].SelectTab(0);
        window.CloseBoards();
        Pump();
    }

    // The control drawn on its own over a transparent bitmap: its four corners must stay see-through (a plank, not a box).
    static void CheckCorners(PlankButton button, string state, string output)
    {
        var size = new PixelSize(Math.Max(1, (int)Math.Ceiling(button.Bounds.Width)), Math.Max(1, (int)Math.Ceiling(button.Bounds.Height)));
        using var bitmap = new RenderTargetBitmap(size);
        bitmap.Render(button);
        bitmap.Save(Path.Combine(output, $"button-{button.Text}-{state}.png"), PngBitmapEncoderOptions.Default);
        var pixels = new byte[size.Width * size.Height * 4];
        var handle = GCHandle.Alloc(pixels, GCHandleType.Pinned);
        try { bitmap.CopyPixels(new PixelRect(size), handle.AddrOfPinnedObject(), pixels.Length, size.Width * 4); }
        finally { handle.Free(); }
        foreach (var (x, y) in new[] { (0, 0), (size.Width - 1, 0), (0, size.Height - 1), (size.Width - 1, size.Height - 1) })
        {
            byte alpha = pixels[(y * size.Width + x) * 4 + 3];
            Check(alpha == 0, $"{button.Text} ({state}): corner ({x},{y}) is painted (alpha {alpha}), not see-through");
        }
    }

    static int Main(string[] args)
    {
        if ((args.Length == 3 && args[0] == "--achievement-icons") ||
            (args.Length == 1 && args[0] == "--process-fixture"))
        {
            Console.ReadLine();
            return 0;
        }
        if (args.Length != 1)
        {
            Console.Error.WriteLine("Usage: LauncherLayoutTests <scratch-output-directory>");
            return 2;
        }
        string output = Path.GetFullPath(args[0]);
        Directory.CreateDirectory(output);
        string fixture = Path.Combine(output, "fixture-" + Guid.NewGuid().ToString("N"));
        string game = Path.Combine(fixture, "Play");
        string userData = Path.Combine(game, "UserData");
        Directory.CreateDirectory(userData);
        File.WriteAllText(Path.Combine(game, "portable.txt"), "");
        string config = Path.Combine(userData, "Config.toml");
        const string initialConfig = "# Preserve custom calibration and unknown values.\n[video]\nhdr = true\nhdr_paper_white_nits = 237.5\nhdr_peak_nits = 1234.0\nunknown_setting = 42\nfullscreen_display = \"NOPE0000/gone\"\n[controller]\nlayout = \"xbox_original\"\n";
        File.WriteAllText(config, initialConfig);
        for (int i = 0; i < 20; i++)
            Directory.CreateDirectory(Path.Combine(userData, "mods", $"{i:D2}-" + new string('M', 100)));
        // A patch mod with a problem (its status line must fit under it), and the generated folder (never listed).
        Directory.CreateDirectory(Path.Combine(userData, "mods", "patch-mod"));
        File.WriteAllText(Path.Combine(userData, "mods", "patch-mod", "patch.json"), "{ \"format\": 9 }");
        Directory.CreateDirectory(Path.Combine(userData, "mods", "!patched"));
        // Texture packs: two from the catalogue and one of the player's own with a long name.
        foreach (var pack in new[] { "40-menu", "50-scoobyhd", "My own pack " + new string('P', 60) })
        {
            Directory.CreateDirectory(Path.Combine(userData, "texture_packs", pack));
            File.WriteAllText(Path.Combine(userData, "texture_packs", pack, "t.png"), "x");
        }

        AppBuilder.Configure<App>().UseSkia().UseHeadless(new AvaloniaHeadlessPlatformOptions { UseHeadlessDrawing = false })
                  .WithInterFont().SetupWithoutStarting();
        try
        {
            CheckGameProcesses();
            Run(fixture, game, config, initialConfig, output);
            Console.WriteLine($"PASS {checks} assertions.");
            return 0;
        }

        catch (Exception e)
        {
            Console.Error.WriteLine(e);
            return 1;
        }
        finally
        {
            try { Directory.Delete(fixture, true); } catch (Exception) { }
        }
    }

    static void CheckGameProcesses()
    {
        string exe = Environment.ProcessPath ?? throw new InvalidOperationException("No test executable path");
        Process Start(params string[] args)
        {
            var info = new ProcessStartInfo(exe) { UseShellExecute = false, RedirectStandardInput = true, CreateNoWindow = true };
            foreach (string arg in args) info.ArgumentList.Add(arg);
            return Process.Start(info) ?? throw new InvalidOperationException("Could not start process fixture");
        }
        using var generator = Start("--achievement-icons", "disc with spaces", "cache with spaces");
        using var game = Start("--process-fixture");
        try
        {
            Check(!GameProcesses.IsGameProcess(generator, exe), "Another launcher's icon generator was mistaken for a game");
            Check(GameProcesses.IsGameProcess(game, exe), "A running game was mistaken for an icon generator");
            Check(!GameProcesses.IsGameProcess(game, exe + ".different"), "A different executable was mistaken for the game");
        }
        finally
        {
            generator.StandardInput.WriteLine();
            game.StandardInput.WriteLine();
            generator.WaitForExit();
            game.WaitForExit();
        }
    }

    static void Run(string fixture, string game, string config, string initialConfig, string output)
    {
        CheckMonitorLabels();
        CheckDocumentsImport(output);
        CheckPackOrder(output);

        var window = new MainWindow(null, new DataPaths(fixture, game), enableServices: false) { Title = "Launcher layout regression checks" };
        window.Show();
        Pump();
        // The fixture never starts SDL; refresh only fills the managed status line.
        _ = window.RefreshGamepads();
        Pump();
        var pads = typeof(MainWindow).GetField("gamepads", System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic)!.GetValue(window)!;
        Check(typeof(Gamepads).GetField("thread", System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic)!.GetValue(pads) == null,
              "Service-disabled fixture started the SDL controller thread");
        Check(!window.GameOwnsControllers && File.ReadAllText(config) == initialConfig,
              "Service-disabled construction/refresh changed ownership or saved preferences");
        Check(window.padStatus.Text?.StartsWith("Looking") == false, "Controller detection status was not filled in");
        window.scene.Showcase(false);

        // ----- Mods page: the status of a patch mod appears once its background check is done; the generated folder stays out of the list -----
        window.ShowBoard("mods");
        var modTexts = () => Texts(window.boards["mods"]);
        for (int i = 0; i < 100 && !modTexts().Any(t => t.Contains("patch format 9")); i++)
        {
            Thread.Sleep(50);
            Pump();
        }
        Check(modTexts().Any(t => t.Contains("patch format 9")), "A patch mod's problem isn't shown on the Mods page");
        Check(modTexts().Contains("patch-mod"), "A patch mod isn't listed");
        Check(!modTexts().Contains("!patched"), "The generated folder is listed as a mod");
        Check(Descendants(window.boards["mods"]).OfType<ActionRow>().Any(b => b.Label == "Add a mod (zip)"), "No row to add a mod");
        Check(Descendants(window.boards["mods"]).OfType<ToggleRow>().Any(r => r.Label == "patch-mod"), "A mod has no on/off switch");
        window.CloseBoards();
        Pump();

        // On the main screen the pointer moves the selected sign too (one lit sign, as with the pad).
        foreach (var sign in new[] { "settings", "extras" })
        {
            window.MouseMove(window.scene.TranslatePoint(window.scene.SignCenter(sign)!.Value, window)!.Value);
            Pump();
            Check(window.scene.FocusedSign == sign, $"Moving the pointer over the {sign} sign didn't select it");
        }
        window.MouseMove(new Point(1, 1));
        Pump();
        Check(window.scene.FocusedSign == "extras", "Moving the pointer off the signs changed the selection");

        var settings = window.boards["settings"];

        void Validate(string name, int tab = 0, string? pageName = null)
        {
            window.boards[name].SelectTab(tab);
            window.ShowBoard(name);
            Pump();
            var board = window.boards[name];
            var stage = (Control)window.Content!;
            string page = pageName ?? name;
            window.SaveShot(Path.Combine(output, $"{window.ClientSize.Width:0}x{window.ClientSize.Height:0}-{page}.png"));
            // Full window, as F10: the menu covers the mansion; header, list, details and prompts inside it and apart.
            Check(board.Bounds == new Rect(stage.Bounds.Size), $"{page}: menu {board.Bounds} doesn't fill the window {stage.Bounds.Size}");
            var parts = board.Children.Skip(1).ToList();  // after the backdrop
            foreach (var part in parts)
                Check(new Rect(board.Bounds.Size).Contains(part.Bounds), $"{page}: {part.GetType().Name} {part.Bounds} escapes the menu {board.Bounds.Size}");
            for (int a = 0; a < parts.Count; a++)
                for (int b = a + 1; b < parts.Count; b++)
                    Check(!parts[a].Bounds.Intersects(parts[b].Bounds), $"{page}: {parts[a].GetType().Name} {parts[a].Bounds} overlaps {parts[b].GetType().Name} {parts[b].Bounds}");
            var scroller = board.Scroller;
            Check(scroller.Bounds.Height >= 2 * MenuRow.RowHeight, $"{page}: room for fewer than two rows ({scroller.Bounds.Height:0})");
            Check(scroller.Extent.Width <= scroller.Viewport.Width + 1,
                $"{page}: content {scroller.Extent.Width} is wider than the page {scroller.Viewport.Width} at {window.ClientSize}");
            var body = board.Page;
            Check(body.Bounds.Right <= scroller.Viewport.Width + 1, $"{page}: page body wider than its viewport");
            // Opening a menu selects its first row in view, and the details panel names it.
            var selected = board.Selected;
            Check(selected != null && selected.IsEffectivelyVisible, $"{page}: no row selected on opening");
            var row0 = selected!;
            var top = row0.TranslatePoint(default, scroller)!.Value.Y;
            Check(top >= -1 && top + row0.Bounds.Height <= scroller.Bounds.Height + 1, $"{page}: the selected row '{row0.Label}' is out of view");
            Check(Descendants(board).OfType<TextBlock>().Any(t => t.Text == row0.Label && t.IsEffectivelyVisible), $"{page}: the details panel doesn't name '{row0.Label}'");
            string Describe(Control c) => $"{c.GetType().Name} '{(c as TextBlock)?.Text ?? (c as MenuRow)?.Label}'" +
                (c is TextBlock or MenuRow ? "" : $" in {string.Join(" < ", c.GetVisualAncestors().Take(3).Select(a => a.GetType().Name + (a is Control { Name: { } n } ? "#" + n : "")))}");
            double Right(Control c) => c.TranslatePoint(new Point(c.Bounds.Width, 0), body)!.Value.X;
            var visible = Descendants(body).OfType<Control>().Where(c => c.IsEffectivelyVisible && c.Bounds.Width > 0).ToList();
            // Report the innermost control that sticks out (its panels stick out with it).
            var outside = visible.Where(c => Right(c) > body.Bounds.Width + 1).ToList();
            var innermost = outside.Where(c => !outside.Any(o => o != c && o.GetVisualAncestors().Contains(c))).ToList();
            Check(innermost.Count == 0, $"{page}: sticks out of the {body.Bounds.Width:0} wide page: " +
                  string.Join("; ", innermost.Take(5).Select(c => $"{Describe(c)} to {Right(c):0} (width {c.Bounds.Width:0})")));
            foreach (var row in visible.OfType<MenuRow>())
                Check(row.Bounds.Width >= 320, $"{page}: row '{row.Label}' too narrow for its name and value ({row.Bounds.Width:0})");
            // The wheel over a choice scrolls the page and never changes (and saves) a setting.
            var firstChoice = Descendants(body).OfType<ChoiceRow>().FirstOrDefault(c => c.IsEffectivelyVisible);
            if (firstChoice != null)
            {
                int was = firstChoice.SelectedIndex;
                var over = firstChoice.TranslatePoint(new Point(firstChoice.Bounds.Width - 60, firstChoice.Bounds.Height / 2), window)!.Value;
                window.MouseWheel(over, new Vector(0, -1));
                Pump();
                Check(firstChoice.SelectedIndex == was, $"{page}: the wheel over a choice changed a setting");
                scroller.ScrollToHome();
                Pump();
            }
            string Signature() => string.Join("\n", Descendants(board).OfType<Control>().Where(c => c.IsEffectivelyVisible)
                .Select(c => $"{c.GetType().Name} {(c as TextBlock)?.Text ?? (c as MenuRow)?.Label} {c.Bounds}"));
            string before = Signature();
            window.CloseBoards();
            Pump();
            window.ShowBoard(name);
            Pump();
            string after = Signature();
            if (before != after)
            {
                File.WriteAllText(Path.Combine(output, "unstable-before.txt"), before);
                File.WriteAllText(Path.Combine(output, "unstable-after.txt"), after);
            }
            Check(before == after, $"{page}: reopening changes layout");
            Console.WriteLine($"PASS {window.ClientSize.Width:0}x{window.ClientSize.Height:0} {page}: viewport {scroller.Viewport}, content {scroller.Extent}");
        }

        // Normal, minimum, below the minimum (a tiling window manager ignores it), very narrow, and back.
        window.MinWidth = window.MinHeight = 0;
        foreach (var size in new[] { new Size(1180, 830), new Size(960, 680), new Size(820, 600), new Size(500, 547), new Size(1180, 830) })
        {
            window.Width = size.Width;
            window.Height = size.Height;
            Pump();
            Check(Math.Abs(window.ClientSize.Width - size.Width) < 1, $"window did not take {size}: {window.ClientSize}");
            // The main screen at this size, for checking the art by eye (title, house, signs, background).
            window.CloseBoards();
            window.scene.Showcase(false);
            Pump();
            window.SaveShot(Path.Combine(output, $"{window.ClientSize.Width:0}x{window.ClientSize.Height:0}-main.png"));
            Validate("settings");
            Validate("settings", 1, "graphics");
            Validate("settings", 2, "controls");
            Validate("mods");
            Validate("extras");
            Validate("extras", 1, "extras-textures");
            Validate("extras", 2, "extras-game");
            Validate("extras", 3, "extras-folders");
            Validate("extras", 4, "extras-about");
            Validate("extras", 5, "extras-achievements");
        }
        Check(File.ReadAllText(config) == initialConfig, "Opening, resizing, or navigation changed configuration");

        var achievements = window.boards["extras"];
        achievements.SelectTab(5);
        window.ShowBoard("extras");
        Pump();
        var achievementRows = Descendants(achievements.Page).OfType<AchievementRow>().ToList();
        Check(achievementRows.Count == 20 && achievementRows.All(r => r.Focusable), "Achievement rows are missing or not navigable");
        using (var template = typeof(LauncherLayoutTests).Assembly.GetManifestResourceStream("recomp-achievements-template")!)
        using (var json = JsonDocument.Parse(template))
        using (var catalog = new StreamReader(typeof(MainWindow).Assembly.GetManifestResourceStream("FrightWorks.achievement_catalog")!))
        {
            var events = json.RootElement.GetProperty("achievements").EnumerateArray().ToArray();
            var entries = catalog.ReadToEnd().Split('\n', StringSplitOptions.RemoveEmptyEntries)
                .Select(line => Regex.Match(line, "^ACHIEVEMENT\\(\"([^\"]+)\", \"([^\"]+)\", \"[^\"]+\", \"([^\"]+)\"\\)"))
                .ToArray();
            Check(events.Length == entries.Length && entries.All(m => m.Success), "Hosted template does not match the catalog");
            Check(events.Select(e => e.GetProperty("id").GetInt32()).Distinct().Count() == events.Length,
                  "Hosted achievement IDs are not unique");
            foreach (var entry in entries)
                Check(events.Count(e => e.GetProperty("event").GetString() == entry.Groups[1].Value &&
                                        e.GetProperty("title").GetString() == entry.Groups[2].Value &&
                                        e.GetProperty("description").GetString() == entry.Groups[3].Value) == 1,
                      "Hosted achievement differs from the local catalog");
        }
        Check(achievements.Page.Children[0] is TextBlock note &&
              note.Text == "Achievements are kept locally for this installation, across saves.",
              "Local achievement storage note is not at the top");
        var mapRow = achievementRows.Single(r => r.Label == "Map");
        achievements.Select(mapRow);
        Pump();
        string iconPath = Path.Combine(game, "test-icon.rgba");
        File.WriteAllBytes(iconPath, new byte[] { 0 });
        mapRow.RefreshIcon(iconPath);
        File.WriteAllBytes(iconPath, new byte[] { (byte)'F', (byte)'W', (byte)'A', (byte)'I', 0, 1, 0, 1, 0, 255, 0, 255 });
        File.SetLastWriteTimeUtc(iconPath, DateTime.UtcNow.AddSeconds(2));
        mapRow.RefreshIcon(iconPath);
        Pump();
        var iconSize = new PixelSize((int)Math.Ceiling(mapRow.Bounds.Width), (int)Math.Ceiling(mapRow.Bounds.Height));
        using (var iconRender = new RenderTargetBitmap(iconSize))
        {
            iconRender.Render(mapRow);
            var pixels = new byte[iconSize.Width * iconSize.Height * 4];
            var handle = GCHandle.Alloc(pixels, GCHandleType.Pinned);
            try { iconRender.CopyPixels(new PixelRect(iconSize), handle.AddrOfPinnedObject(), pixels.Length, iconSize.Width * 4); }
            finally { handle.Free(); }
            int at = ((iconSize.Height / 2) * iconSize.Width + 39) * 4;
            Check(pixels[at + 1] > 240 && pixels[at] < 15 && pixels[at + 2] < 15,
                  "A valid replacement icon was not rendered after a corrupt cache entry");
        }
        Check(Texts(achievements).Contains("Collect the Map power-up."), "Selected achievement does not show its unlock description");
        Check(achievementRows.Single(r => r.Label == "Black Knight").Details == "Defeat the Black Knight.",
              "Boss achievement description");
        Check(achievementRows.Single(r => r.Label == "All Scooby Snacks").Details == "Collect every Scooby Snack across the game.",
              "Snack achievement description");
        Check(achievementRows.Single(r => r.Label == "All warp gates").Details == "Unlock every warp gate across the game.",
              "Warp achievement description");
        Check(ControlAutomationPeer.CreatePeerForElement(mapRow).GetName() == "Map, Locked", "First-run achievement state");
        Directory.CreateDirectory(Path.Combine(game, "UserData", "Achievements", "Map"));
        File.WriteAllText(Path.Combine(game, "UserData", "Achievements", "all-snacks"), "invalid");
        window.ShowBoard("extras");
        Pump();
        Check(ControlAutomationPeer.CreatePeerForElement(mapRow).GetName() == "Map, Unlocked", "Unlock did not refresh");
        Check(mapRow.Details == "Collect the Map power-up.", "Unlock description changed when unlocked");
        var snacksRow = achievementRows.Single(r => r.Label == "All Scooby Snacks");
        Check(ControlAutomationPeer.CreatePeerForElement(snacksRow).GetName() == "All Scooby Snacks, Unavailable",
              "Malformed marker did not report an error");
        Check(snacksRow.Details != null && snacksRow.Details.Contains("Collect every Scooby Snack across the game.") &&
              snacksRow.Details.Contains("could not be read"), "Unavailable achievement lost its unlock description or error");
        var resetRow = Descendants(achievements.Page).OfType<ActionRow>().Single(r => r.Label == "Reset local achievements");
        var markerRoot = Path.Combine(game, "UserData", "Achievements");
        Directory.CreateDirectory(Path.Combine(markerRoot, "unrelated"));
        try
        {
            MainWindow.ResetAchievementMarkers(Path.Combine(game, "UserData"), new[] { "Map", "all-snacks" });
            Check(false, "Reset accepted a malformed marker");
        }
        catch (IOException) { }
        Check(Directory.Exists(Path.Combine(markerRoot, "Map")), "Reset removed a marker before checking for errors");
        File.Delete(Path.Combine(markerRoot, "all-snacks"));

        void ResetDialog(string buttonText)
        {
            resetRow.Activate();
            Pump();
            var dialog = window.OwnedWindows.Single();
            var text = string.Join(" ", Descendants(dialog).OfType<TextBlock>().Select(t => t.Text));
            Check(text.Contains("permanently") && text.Contains("cannot be undone") &&
                  text.Contains("saves") && text.Contains("RecompLauncher"), "Reset confirmation does not explain its consequences");
            var buttons = Descendants(dialog).OfType<PlankButton>().ToArray();
            Check(buttons.Select(b => b.Text).SequenceEqual(new[] { "Cancel", "Reset achievements" }),
                  "Reset confirmation choices");
            Check(dialog.FocusManager?.GetFocusedElement() == buttons[0], "Reset confirmation did not focus Cancel");
            var button = buttons.Single(b => b.Text == buttonText);
            var point = button.TranslatePoint(new Point(button.Bounds.Width / 2, button.Bounds.Height / 2), dialog)!.Value;
            dialog.MouseMove(point);
            dialog.MouseDown(point, MouseButton.Left);
            dialog.MouseUp(point, MouseButton.Left);
            Pump();
        }
        ResetDialog("Cancel");
        Check(Directory.Exists(Path.Combine(markerRoot, "Map")), "Cancel removed an achievement");
        ResetDialog("Reset achievements");
        Check(!Directory.Exists(Path.Combine(markerRoot, "Map")) && Directory.Exists(Path.Combine(markerRoot, "unrelated")),
              "Reset did not remove only known achievement markers");
        window.ShowBoard("extras");
        Pump();
        Check(ControlAutomationPeer.CreatePeerForElement(mapRow).GetName() == "Map, Locked", "Reset state did not refresh");
        window.CloseBoards();

        // ----- Keys (the menu's own, as F10's) and accessibility -----
        void Press(Key key, PhysicalKey physical)
        {
            window.KeyPress(key, RawInputModifiers.None, physical, null);
            window.KeyRelease(key, RawInputModifiers.None, physical, null);
            Pump();
        }
        window.showControlsTab!(false);
        window.ShowBoard("settings");
        Pump();
        var display = settings.Page;
        var displayRows = settings.Rows.ToList();
        Check(settings.SelectedTab == 0 && settings.Selected == displayRows[0], "Settings didn't open on Display's first row");
        Press(Key.E, PhysicalKey.E);
        Check(settings.SelectedTab == 1 && settings.Selected != null && settings.Page != display, "E didn't go to the next page");
        Press(Key.E, PhysicalKey.E);
        Press(Key.E, PhysicalKey.E);
        Check(settings.SelectedTab == 2, "E past the last page didn't stop there");
        Press(Key.Q, PhysicalKey.Q);
        Press(Key.Q, PhysicalKey.Q);
        Press(Key.Q, PhysicalKey.Q);
        Check(settings.SelectedTab == 0, "Q didn't go back to the first page");
        Press(Key.Down, PhysicalKey.ArrowDown);
        Check(settings.Selected == displayRows[1], "Down didn't select the next row");
        Press(Key.Up, PhysicalKey.ArrowUp);
        Press(Key.Up, PhysicalKey.ArrowUp);
        Check(settings.Selected == displayRows[0], "Up past the first row didn't stop there");
        // The pointer moves the selection, as the pad does, and the keys go on from there.
        var hovered = displayRows[2];
        window.MouseMove(hovered.TranslatePoint(new Point(40, hovered.Bounds.Height / 2), window)!.Value);
        Pump();
        Check(settings.Selected == hovered && hovered.IsFocused, "Moving the pointer over a row didn't select it");
        Press(Key.Up, PhysicalKey.ArrowUp);
        Check(settings.Selected == displayRows[1], "Up after the pointer didn't go on from the row under it");
        window.MouseMove(new Point(1, 1));
        Pump();
        Check(settings.Selected == displayRows[1], "Moving the pointer off the rows changed the selection");
        foreach (var (row, type) in new (MenuRow, AutomationControlType)[]
                 { (displayRows[0], AutomationControlType.ComboBox), (window.autoLayout, AutomationControlType.CheckBox),
                   (Descendants(window.boards["mods"]).OfType<ActionRow>().First(), AutomationControlType.Button) })
        {
            var peer = ControlAutomationPeer.CreatePeerForElement(row);
            Check(peer.GetAutomationControlType() == type && peer.GetName() == row.Label, $"'{row.Label}' reads as {peer.GetAutomationControlType()} '{peer.GetName()}'");
        }
        Press(Key.Escape, PhysicalKey.Escape);
        Check(!settings.IsVisible && window.OpenMenu == null, "Escape didn't close the menu");
        window.ShowBoard("settings");
        Pump();

        // ----- Settings are saved, and nothing else in the file changes -----
        var boxes = Descendants(display).OfType<ChoiceRow>().ToList();
        Check(settings.Selected == boxes[0], "Reopening didn't select the first row");
        Press(Key.Right, PhysicalKey.ArrowRight);  // Borderless fullscreen to Window
        string saved = File.ReadAllText(config);
        Check(saved.Contains("display_mode = \"windowed\""), "Changed display setting was not saved");
        Check(saved.Contains("hdr = true") && saved.Contains("hdr_paper_white_nits = 237.5") &&
              saved.Contains("hdr_peak_nits = 1234.0") && saved.Contains("unknown_setting = 42"),
              "Changing another setting overwrote custom HDR/unknown values");
        bool hasMonitorRow = Descendants(display).OfType<MenuRow>().Any(r => r.Label == "Fullscreen monitor" && r.IsVisible);
        if (MainWindow.MonitorChoice)
        {
            Check(hasMonitorRow, "Fullscreen monitor row is missing");
            var monitorBox = boxes[1];
            Check((string)monitorBox.SelectedItem! == "Saved monitor (not connected)", "A missing monitor is not shown as saved");
            Check(saved.Contains("fullscreen_display = \"NOPE0000/gone\""), "Another setting dropped the saved monitor");
            monitorBox.SelectedIndex = 0;
            Check(File.ReadAllText(config).Contains("fullscreen_display = \"auto\""), "Automatic monitor was not saved");
        }
        else
        {
            Check(!hasMonitorRow, "Fullscreen monitor row shown where the game can't pick a monitor");
            Check(saved.Contains("fullscreen_display = \"NOPE0000/gone\""), "Another setting dropped the saved monitor");
        }

        // ----- Holidays: confetti fireworks is a choice like the others, saved in [game] and off unless picked -----
        window.boards["extras"].SelectTab(2);  // Game (only the open page is in the tree)
        window.ShowBoard("extras");
        Pump();
        var holidayBox = Descendants(window.boards["extras"]).OfType<ChoiceRow>().Single(c => c.Items.Contains("Confetti fireworks"));
        Check((string)holidayBox.SelectedItem! == "By today's date", "Holidays doesn't start on today's date");
        Check(new GameConfig(config).Get("game", "holiday") == null, "Opening Extras saved a holiday");
        Pick(holidayBox, "Confetti fireworks");
        Check(new GameConfig(config).Get("game", "holiday") == "confetti", "Confetti fireworks wasn't saved as holiday = confetti");
        Check(File.ReadAllText(config).Contains("unknown_setting = 42"), "Changing the holiday overwrote another setting");
        Pick(holidayBox, "By today's date");
        Check(new GameConfig(config).Get("game", "holiday") == "auto", "Going back to today's date wasn't saved");
        window.CloseBoards();
        Pump();

        // ----- Textures with the mouse: a pack dragged by its name moves (the folders are renumbered); a click on its
        // switch flips it -----
        window.boards["extras"].SelectTab(1);
        window.ShowBoard("extras");
        Pump();
        var extrasMenu = window.boards["extras"];
        string PackFolders() => string.Join(",", TexturePacks.List(Path.GetDirectoryName(config)!).Select(i => i.Folder));
        var packRows = extrasMenu.Rows.OfType<OrderRow>().ToList();
        Check(packRows.Count == 3 && packRows[0].Label == "Menu pack", "The fixture's packs aren't listed");
        var dragged = packRows[0];
        var grab = dragged.TranslatePoint(new Point(60, dragged.Bounds.Height / 2), window)!.Value;
        window.MouseMove(grab);
        window.MouseDown(grab, MouseButton.Left);
        Pump();
        for (int i = 1; i <= 6; i++)
        {
            window.MouseMove(grab + new Vector(0, i * MenuRow.RowHeight * 1.5 / 6));
            Pump();
        }
        Check(dragged.Carrying && extrasMenu.Rows.OfType<OrderRow>().ToList().IndexOf(dragged) == 1, "Dragging a pack down a row didn't move it");
        window.MouseUp(grab + new Vector(0, MenuRow.RowHeight * 1.5), MouseButton.Left);
        for (int i = 0; i < 100 && !PackFolders().StartsWith("10-scoobyhd,20-menu,"); i++) { Thread.Sleep(10); Pump(); }
        Check(PackFolders().StartsWith("10-scoobyhd,20-menu,30-My own pack"), "Dropping a dragged pack didn't renumber the folders: " + PackFolders());
        Pump();
        var own = extrasMenu.Rows.OfType<OrderRow>().Single(r => r.Label.StartsWith("My own pack"));
        // The value's left arrow (the value takes 46% of the row, 170 to 360 wide, 14 from the right edge).
        double valueLeft = own.Bounds.Width - 14 - Math.Clamp(own.Bounds.Width * 0.46, 170, 360);
        var toggle = own.TranslatePoint(new Point(valueLeft + 14, own.Bounds.Height / 2), window)!.Value;
        window.MouseMove(toggle);
        window.MouseDown(toggle, MouseButton.Left);
        window.MouseUp(toggle, MouseButton.Left);
        Pump();
        Check(File.Exists(Path.Combine(Path.GetDirectoryName(config)!, "texture_packs", own.Key, "disabled")), "A click on a pack's left arrow didn't switch it off");
        window.boards["extras"].SelectTab(0);
        window.CloseBoards();
        Pump();

        CheckInterpolationLock(window, fixture, game, config, output);

        // ----- A Config.toml that can't be written: the launcher asks Continue or Quit, it doesn't close -----
        string beforeReadOnly = File.ReadAllText(config);
        File.SetAttributes(config, FileAttributes.ReadOnly);
        Fault.Owner = window;
        try
        {
            Dispatcher.UIThread.Post(() => boxes[0].SelectedIndex = 0);  // a changed setting, run as a posted job
            Window? shown = null;
            for (var waited = System.Diagnostics.Stopwatch.StartNew(); shown == null && waited.Elapsed.TotalSeconds < 5;)
            {
                Thread.Sleep(10);
                Pump();
                shown = window.OwnedWindows.FirstOrDefault();
            }
            Check(shown != null, "A setting that can't be saved showed no dialog");
            Window fault = shown!;
            var faultText = string.Join(" | ", Descendants(fault).OfType<TextBlock>().Select(t => t.Text));
            Check(faultText.Contains("Config.toml") && faultText.Contains("UnauthorizedAccessException"), "The dialog doesn't name the problem: " + faultText);
            var faultButtons = Descendants(fault).OfType<PlankButton>().Select(b => b.Text).ToList();
            // The dialogs keep the plank buttons: see-through corners in every state (released elsewhere: no click).
            foreach (var button in Descendants(fault).OfType<PlankButton>().ToArray())
            {
                var middle = button.TranslatePoint(new Point(button.Bounds.Width / 2, button.Bounds.Height / 2), fault)!.Value;
                CheckCorners(button, "normal", output);
                fault.MouseMove(middle);
                Pump();
                Check(button.IsPointerOver, $"{button.Text}: the pointer over it doesn't count as hover");
                CheckCorners(button, "hover", output);
                fault.MouseDown(middle, MouseButton.Left);
                Pump();
                CheckCorners(button, "pressed", output);
                fault.MouseMove(new Point(1, 1));
                fault.MouseUp(new Point(1, 1), MouseButton.Left);
                button.IsEnabled = false;
                Pump();
                CheckCorners(button, "disabled", output);
                button.IsEnabled = true;
                Pump();
            }
            Check(fault.IsVisible, "A press released off the button closed the dialog");
            Check(faultButtons.SequenceEqual(new[] { "Continue", "Quit" }), "The dialog's buttons are " + string.Join(",", faultButtons));
            var @continue = Descendants(fault).OfType<PlankButton>().Single(b => b.Text == "Continue");
            var press = @continue.TranslatePoint(new Point(@continue.Bounds.Width / 2, @continue.Bounds.Height / 2), fault)!.Value;
            fault.MouseMove(press);
            fault.MouseDown(press, MouseButton.Left);
            fault.MouseUp(press, MouseButton.Left);
            Pump();
            Check(!fault.IsVisible && window.IsVisible, "Continue did not close the dialog and leave the launcher open");
            Check(File.ReadAllText(config) == beforeReadOnly, "A failed save changed the configuration");

            // An unawaited task that fails reports too (the `_ = Task()` handlers), and a second fault doesn't stack dialogs.
            var faults = new List<Exception>();
            Fault.Override = e => { faults.Add(e); return Task.CompletedTask; };
            Task.Run(() => throw new IOException("background task")).Watch();
            for (var waited = System.Diagnostics.Stopwatch.StartNew(); faults.Count == 0 && waited.Elapsed.TotalSeconds < 5;) { Thread.Sleep(10); Pump(); }
            Check(faults.Count == 1 && faults[0].Message == "background task", "A failed unawaited task was not reported");
            Dispatcher.UIThread.Post(() => throw new InvalidOperationException("posted job"));
            Pump();
            Check(faults.Count == 2 && faults[1].Message == "posted job", "An exception in a posted job was not reported");
            Check(window.IsVisible && !window.OwnedWindows.Any(), "A reported fault left the launcher closed or a dialog behind");
        }
        finally
        {
            Fault.Override = null;
            Fault.Owner = null;
            File.SetAttributes(config, FileAttributes.Normal);
        }

        // ----- The Xbox-only button rows follow the layout -----
        window.layoutBox.SelectedIndex = 0;
        window.showControlsTab!(true);
        Pump();
        var xboxLabel = Descendants(settings).OfType<MenuRow>().Single(l => l.Label == "Black (sneak)");
        Check(!xboxLabel.IsVisible, "GameCube layout did not hide Xbox-only mapping");
        window.layoutBox.SelectedIndex = 1;
        Pump();
        Check(xboxLabel.IsVisible, "Xbox layout did not restore Xbox-only mapping");

        // ----- Play starts the game (Linux: a stand-in script for the game) and the launcher steps aside -----
        if (!OperatingSystem.IsWindows())
        {
            var sys = Path.Combine(fixture, "Disc", "DATA", "sys");
            Directory.CreateDirectory(sys);
            File.WriteAllBytes(Path.Combine(sys, "boot.bin"), System.Text.Encoding.ASCII.GetBytes("GIHE78\0\u0001"));
            string stub = Path.Combine(game, DataPaths.GameExe), marker = Path.Combine(game, "started.txt"),
                release = Path.Combine(game, "release.txt");
            // The stand-in runs until the test lets it go (the launcher comes back as soon as the game ends), 20 s at most,
            // so a failed check leaves no process behind.
            File.WriteAllText(stub, "#!/bin/sh\npwd > started.txt\ni=0\n" +
                                    "while [ ! -f release.txt ] && [ $i -lt 400 ]; do sleep 0.05; i=$((i + 1)); done\n");
            File.SetUnixFileMode(stub, UnixFileMode.UserRead | UnixFileMode.UserWrite | UnixFileMode.UserExecute);
            window.CloseBoards();
            window.launchInFixture = true;  // services stay off (no controller polling); only the launch is allowed
            Pump();
            var play = window.scene.SignCenter("play")!.Value;
            var at = window.scene.TranslatePoint(play, window)!.Value;
            window.MouseMove(at);
            window.MouseDown(at, MouseButton.Left);
            window.MouseUp(at, MouseButton.Left);
            for (var waited = System.Diagnostics.Stopwatch.StartNew(); !File.Exists(marker) && waited.Elapsed.TotalSeconds < 10;)
            {
                Thread.Sleep(25);
                Pump();
            }
            Check(File.Exists(marker), "Play did not start the game");
            Check(File.ReadAllText(marker).Trim() == game, "The game did not start in its own folder");
            Check(window.WindowState == WindowState.Minimized, "The launcher did not minimise when the game started");

            // A clean quit brings the launcher back too (the pad can't reach a minimised one).
            File.WriteAllText(release, "");
            for (var waited = System.Diagnostics.Stopwatch.StartNew(); window.WindowState != WindowState.Normal && waited.Elapsed.TotalSeconds < 10;)
            {
                Thread.Sleep(25);
                Pump();
            }
            Check(window.WindowState == WindowState.Normal, "The launcher stayed minimised after the game quit");

            // A game that ends with an error brings the launcher back with a message (it used to look like Play did nothing).
            File.WriteAllText(stub, "#!/bin/sh\nexit 3\n");
            window.WindowState = WindowState.Normal;
            Thread.Sleep(300);
            Pump();
            window.MouseMove(at);
            window.MouseDown(at, MouseButton.Left);
            window.MouseUp(at, MouseButton.Left);
            Window? dialog = null;
            for (var waited = System.Diagnostics.Stopwatch.StartNew(); dialog == null && waited.Elapsed.TotalSeconds < 10;)
            {
                Thread.Sleep(25);
                Pump();
                dialog = window.OwnedWindows.FirstOrDefault();
            }
            Check(dialog != null, "A game that failed at start left no message");
            Check(Descendants(dialog!).OfType<TextBlock>().Any(t => t.Text?.Contains("exit code 3") == true), "The message doesn't give the exit code");
            Check(window.WindowState == WindowState.Normal, "The launcher stayed minimised after the game failed");
            dialog!.Close();
            Pump();
        }

        window.Close();
        Pump();
    }
}
