using System.Globalization;
using System.Text;

namespace FrightWorks;

// The PS2 and Xbox extras for the game's own disc page (F10 > Extras > Discs, which the game shows at its start, before
// it reads anything: wiicompiled/runtime/src/game_setup.cpp). This exe run with no window does what the launcher's
// Extras > Discs does, with the same code (Ps2Cutscenes, XboxTextures, XboxAudio):
//   --extras status <UserData>                       one line: extras <cutscenes> <xbox textures> <xbox sounds>
//   --extras add <UserData> <GameCube disc> <image>  copies the cutscenes (and from an Xbox disc its textures and
//                                                    sound), printing "progress <0..1> <text>" lines; "note <text>"
//                                                    when only some of the cutscenes were on the disc
//   --extras remove <UserData>                       removes them all
// <GameCube disc> is the game's extracted disc (its [paths] dvd_root): the cutscenes are checked against its levels.
// A failed job prints "error <message>". Exit codes: 0 done, 1 error, 2 wrong arguments.
static class ExtrasJobs
{
    public const string Flag = "--extras";

    public static int Run(string[] args) =>
        Run(args, new StreamWriter(Console.OpenStandardOutput(), new UTF8Encoding(false)) { AutoFlush = true });

    public static int Run(string[] args, TextWriter output)
    {
        if (args.Length < 3 || args[0] != Flag) return Usage(output);
        string job = args[1], userData = args[2];
        try
        {
            switch (job)
            {
            case "status" when args.Length == 3:
                output.WriteLine(string.Join(' ', "extras", Ps2Cutscenes.Count(userData), XboxTextures.Count(userData), XboxAudio.Count(userData)));
                return 0;
            case "add" when args.Length == 5:
                return Add(userData, args[3], args[4], output);
            case "remove" when args.Length == 3:
                Ps2Cutscenes.Remove(userData);
                XboxTextures.Remove(userData);
                XboxAudio.Remove(userData);
                return 0;
            default:
                return Usage(output);
            }
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or InvalidDataException or InvalidOperationException)
        {
            return Error(output, 1, e.Message);
        }
    }

    // As the launcher's ChoosePs2Disc: the cutscenes, then from an Xbox disc its textures (a texture pack, last among the
    // packs when it is new) and its sound. The bar: cutscenes to 0.4, textures to 0.8, sound to 1 (a PS2 disc: cutscenes
    // all the way).
    static int Add(string userData, string gcDisc, string image, TextWriter output)
    {
        if (!File.Exists(Path.Combine(gcDisc, "sys", "boot.bin")))
            return Error(output, 1, "Set up the GameCube disc first: the cutscenes are checked against its levels.");
        bool xbox;
        try
        {
            using var probe = Ps2Cutscenes.OpenImage(image);
            xbox = probe is Ps2Cutscenes.Xdvdfs;
        }
        catch (InvalidDataException e) { return Error(output, 1, e.Message); }
        Action<int, int, string> Stage(double from, double to, string what) => (done, total, name) =>
            Progress(output, from + (to - from) * (total > 0 ? (double)done / total : 0),
                     name.Length > 0 ? $"{what} {done + 1} of {total}: {name}" : "Copying");
        var result = Ps2Cutscenes.Copy(image, gcDisc, userData, Stage(0, xbox ? 0.4 : 1, "Looking for cutscenes"));
        if (result.Problem.Length > 0) return Error(output, 1, result.Problem);
        if (result.Expected == Ps2Cutscenes.ExpectedXbox)
        {
            bool hadXbox = TexturePacks.List(userData).Any(i => XboxTextures.IsPack(i.Folder));
            using (var disc = Ps2Cutscenes.OpenImage(image))
                XboxTextures.Copy(disc, gcDisc, userData, Stage(0.4, 0.8, "Taking the Xbox textures"));
            if (!hadXbox) XboxPackLast(userData);
            using (var disc = Ps2Cutscenes.OpenImage(image))
                XboxAudio.Copy(disc, gcDisc, userData, Stage(0.8, 1, "Taking the Xbox sound"));
        }
        if (result.Copied < result.Expected)
            output.WriteLine($"note Copied {result.Copied} of the {result.Expected} cutscenes on that disc: the others play as movies.");
        Progress(output, 1, "Done");
        return 0;
    }

    // The Xbox textures go last among the packs when they arrive, where the game used to load them (MainWindow.XboxPackLast).
    static void XboxPackLast(string userData)
    {
        var packs = TexturePacks.List(userData);
        if (packs.FirstOrDefault(i => XboxTextures.IsPack(i.Folder)) is not { } xbox || packs[^1] == xbox) return;
        try { TexturePacks.Reorder(userData, packs.Where(i => i != xbox).Select(i => i.Folder).Append(xbox.Folder).ToList()); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
    }

    static void Progress(TextWriter output, double fraction, string text) =>
        output.WriteLine("progress " + Math.Clamp(fraction, 0, 1).ToString("0.###", CultureInfo.InvariantCulture) + " " +
                         text.Replace('\r', ' ').Replace('\n', ' '));

    static int Error(TextWriter output, int code, string message)
    {
        output.WriteLine("error " + message.Replace('\r', ' ').Replace('\n', ' '));
        return code;
    }

    static int Usage(TextWriter output) =>
        Error(output, 2, "Usage: --extras status <UserData> | add <UserData> <GameCube disc> <image> | remove <UserData>");
}
