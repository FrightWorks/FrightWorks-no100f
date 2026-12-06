using System.Text;
using FrightWorks.ModPatches;

namespace FrightWorks;

// The mods for the game's own mods page (F10 > Extras > Mods, which the game shows at its start, before it reads any
// mod: wiicompiled/runtime/src/game_setup.cpp). This exe run with no window does what the launcher's Mods page does,
// with the same code (ModZip, PatchBuilder):
//   --mods list <UserData> <GameCube disc>                 builds the level patches the mods ask for (as the launcher
//                                                           does before Play), then lists the mods: "mod on|off <name>",
//                                                           each followed by "status <text>" when there is something to
//                                                           say; "note <text>" when no level patch could be applied
//   --mods add <UserData> <GameCube disc> <zip> [--replace] adds a mod from its zip, then lists as above; a mod of the
//                                                           same name is only replaced with --replace: without it,
//                                                           "exists <name>" and exit code 3
// The mods are <UserData>/mods (a "disabled" file in one switches it off: the game writes that itself). <GameCube disc>
// is the game's extracted disc (its [paths] dvd_root), which the level patches are made from. Nothing here checks for a
// running game: the game runs these before it reads the mods. A failed job prints "error <message>".
// Exit codes: 0 done, 1 error, 2 wrong arguments, 3 the mod is there already.
static class ModJobs
{
    public const string Flag = "--mods";

    public static int Run(string[] args) =>
        Run(args, new StreamWriter(Console.OpenStandardOutput(), new UTF8Encoding(false)) { AutoFlush = true });

    public static int Run(string[] args, TextWriter output)
    {
        if (args.Length < 4 || args[0] != Flag) return Usage(output);
        string job = args[1], userData = args[2], disc = args[3];
        try
        {
            switch (job)
            {
            case "list" when args.Length == 4:
                List(userData, disc, output);
                return 0;
            case "add" when args.Length == 5 || (args.Length == 6 && args[5] == "--replace"):
                return Add(userData, disc, args[4], args.Length == 6, output);
            default:
                return Usage(output);
            }
        }
        catch (Exception e) when (e is PatchException or IOException or UnauthorizedAccessException or InvalidDataException)
        {
            return Error(output, 1, e.Message);
        }
    }

    static string Mods(string userData) => Path.Combine(userData, "mods");
    static string Cache(string userData) => Path.Combine(userData, "Cache");

    // As the launcher's Mods page: the folders in the mods folder by name, without the generated one.
    static void List(string userData, string disc, TextWriter output)
    {
        var mods = Mods(userData);
        var result = PatchBuilder.Ensure(mods, disc, Cache(userData));
        if (result.Error != null)
            output.WriteLine(Line("note The mods that change levels couldn't be applied, so the game starts without them. " + result.Error));
        if (!Directory.Exists(mods)) return;
        foreach (var dir in Directory.GetDirectories(mods).Where(ModPatchPanel.IsListed).OrderBy(d => d, StringComparer.OrdinalIgnoreCase))
        {
            var name = Path.GetFileName(dir);
            output.WriteLine(Line((File.Exists(Path.Combine(dir, "disabled")) ? "mod off " : "mod on ") + name));
            if (result.Mods.TryGetValue(name, out var status) && status.Text.Length > 0) output.WriteLine(Line("status " + status.Text));
        }
    }

    // As the launcher's Add a mod: unpack and check the zip, then put it in the mods folder.
    static int Add(string userData, string disc, string zip, bool replace, TextWriter output)
    {
        var mods = Mods(userData);
        var mod = ModZip.Prepare(zip, Cache(userData));
        if (ModZip.Exists(mod, mods) && !replace)
        {
            ModZip.Discard(mod);
            output.WriteLine(Line("exists " + mod.Name));
            return 3;
        }
        ModZip.Commit(mod, mods);  // cleans up after itself, keeping an old copy it couldn't put back
        output.WriteLine(Line("added " + mod.Name));
        List(userData, disc, output);
        return 0;
    }

    static string Line(string text) => text.Replace('\r', ' ').Replace('\n', ' ');

    static int Error(TextWriter output, int code, string message)
    {
        output.WriteLine(Line("error " + message));
        return code;
    }

    static int Usage(TextWriter output) =>
        Error(output, 2, "Usage: --mods list <UserData> <GameCube disc> | add <UserData> <GameCube disc> <zip> [--replace]");
}
