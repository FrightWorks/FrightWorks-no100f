using System.Globalization;
using System.Text;

namespace FrightWorks;

// The texture packs for the game's own menu (F10 > Extras > Texture packs): this exe run with no window does the file
// work, so the rules live in one place (TexturePacks.cs) for the launcher and the game. The game runs one job at a time
// and reads its output (wiicompiled/runtime/src/texture_packs.cpp):
//   --packs list <UserData>                  one line per pack folder in the game's order, then one per catalogue pack
//                                            not downloaded yet (tab-separated, UTF-8):
//                                              pack <folder> <on|off> <known|xbox|own> <name> <about>
//                                              download <id> <name> <MB> <about>
//   --packs order <UserData> <folder>...     renumbers the folders for this order (TexturePacks.Reorder); every folder,
//                                            current names
//   --packs remove <UserData> <folder>       deletes a downloaded pack (never a folder the player put there)
//   --packs download <UserData> <id> [--watch-stdin]
//                                            downloads, checks and unpacks a catalogue pack (id: its folder name without
//                                            the number), printing "progress <0..1> <text>" lines. With --watch-stdin
//                                            the end of the input (the game closed it, or quit) cancels it cleanly.
// The game changes the folders while it runs, which the launcher doesn't: the game reads the folders again afterwards
// (aurora_texture_replacement_reload) and loads each picture when it is drawn, so nothing it holds goes stale. A failed
// job prints "error <message>". Exit codes: 0 done, 1 error, 2 wrong arguments, 4 cancelled.
static class PackJobs
{
    public const string Flag = "--packs";

    public static int Run(string[] args)
    {
        var output = new StreamWriter(Console.OpenStandardOutput(), new UTF8Encoding(false)) { AutoFlush = true };
        using var cancel = new CancellationTokenSource();
        if (args.Contains("--watch-stdin"))
        {
            var input = Console.OpenStandardInput();
            new Thread(() =>
            {
                try { while (input.Read(new byte[256]) > 0) { } }
                catch (Exception) { }
                cancel.Cancel();
            }) { IsBackground = true }.Start();
        }
        return Run(args.Where(a => a != "--watch-stdin").ToArray(), output, cancel.Token);
    }

    public static int Run(string[] args, TextWriter output, CancellationToken cancel)
    {
        if (args.Length < 3 || args[0] != Flag) return Usage(output);
        string job = args[1], userData = args[2];
        var rest = args.Skip(3).ToArray();
        try
        {
            switch (job)
            {
            case "list" when rest.Length == 0:
                List(userData, output);
                return 0;
            case "order" when rest.Length > 0:
                var current = TexturePacks.List(userData).Select(i => i.Folder).ToList();
                if (rest.Length != current.Count || rest.Distinct().Count() != rest.Length || rest.Any(f => !current.Contains(f)))
                    return Error(output, 1, "The texture packs folder changed: look at it again.");
                TexturePacks.Reorder(userData, rest);
                return 0;
            case "remove" when rest.Length == 1:
                var found = TexturePacks.List(userData).FirstOrDefault(i => i.Folder == rest[0]);
                if (found == null) return Error(output, 1, "That pack isn't in the texture packs folder any more.");
                if (found.Known is not { } known) return Error(output, 1, "Only a downloaded pack can be removed here: delete your own pack's folder.");
                TexturePacks.Remove(userData, known);
                return 0;
            case "download" when rest.Length == 1:
                return Download(userData, rest[0], output, cancel);
            default:
                return Usage(output);
            }
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or InvalidDataException or InvalidOperationException)
        {
            return Error(output, 1, e.Message);
        }
    }

    static void List(string userData, TextWriter output)
    {
        var installed = TexturePacks.List(userData);
        foreach (var pack in installed)
        {
            string kind = pack.Known != null ? "known" : XboxTextures.IsPack(pack.Folder) ? "xbox" : "own";
            string about = pack.Known is { } k ? $"{k.About} By {k.Credit}." : "";
            Line(output, "pack", pack.Folder, pack.Enabled ? "on" : "off", kind, pack.Name, about);
        }
        foreach (var pack in TexturePacks.All.Where(p => installed.All(i => i.Known != p)))
            Line(output, "download", TexturePacks.BaseName(pack.Folder), pack.Name, (pack.ApproxBytes >> 20).ToString(CultureInfo.InvariantCulture),
                 $"{pack.About} By {pack.Credit}.");
    }

    static int Download(string userData, string id, TextWriter output, CancellationToken cancel)
    {
        var pack = TexturePacks.All.FirstOrDefault(p => TexturePacks.BaseName(p.Folder).Equals(id, StringComparison.OrdinalIgnoreCase));
        if (pack == null) return Error(output, 1, $"There is no texture pack called {id}.");
        int shown = -1;
        bool unpacking = false;
        var report = new SyncProgress<(long done, long total)>(p =>
        {
            if (p.total > 0 && p.done >= p.total)
            {
                if (unpacking) return;
                unpacking = true;
                Progress(output, 1, "Unpacking");
                return;
            }
            int permille = p.total > 0 ? (int)(p.done * 1000 / p.total) : 0;
            if (permille == shown && p.total > 0) return;
            if (p.total <= 0 && shown >= 0 && (p.done >> 20) == shown) return;
            shown = p.total > 0 ? permille : (int)(p.done >> 20);
            Progress(output, permille / 1000.0, p.total > 0 ? $"{p.done >> 20} of {p.total >> 20} MB" : $"{p.done >> 20} MB");
        });
        Progress(output, 0, "Starting");
        try { TexturePacks.Download(userData, pack, report, cancel).GetAwaiter().GetResult(); }
        catch (OperationCanceledException) when (cancel.IsCancellationRequested) { return Error(output, 4, "Cancelled."); }
        catch (HttpRequestException e) { return Error(output, 1, e.Message); }
        Progress(output, 1, "Done");
        return 0;
    }

    // Reports on the thread that made them, in order (Progress<T> posts them to the thread pool).
    sealed class SyncProgress<T>(Action<T> act) : IProgress<T>
    {
        public void Report(T value) => act(value);
    }

    // Tabs and line breaks in a field would split it.
    static void Line(TextWriter output, params string[] fields) =>
        output.WriteLine(string.Join('\t', fields.Select(f => f.Replace('\t', ' ').Replace('\r', ' ').Replace('\n', ' '))));

    static void Progress(TextWriter output, double fraction, string text) =>
        output.WriteLine("progress " + Math.Clamp(fraction, 0, 1).ToString("0.###", CultureInfo.InvariantCulture) + " " + text);

    static int Error(TextWriter output, int code, string message)
    {
        output.WriteLine("error " + message.Replace('\r', ' ').Replace('\n', ' '));
        return code;
    }

    static int Usage(TextWriter output) =>
        Error(output, 2, "Usage: --packs list|order|remove|download <UserData> [folders | folder | id] [--watch-stdin]");
}
