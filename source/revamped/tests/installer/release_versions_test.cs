// MO2 Revamped: the installer's version comparison, which decides whether a setup
// updates a folder or would put an older version over it (not shipped). The
// installer's sources are compiled into a library beside this program; only that
// pure function of it is called. Build and run: coverage.ps1 -Only own in ..\cpp.
using System;
using System.Reflection;

internal static class ReleaseVersionsTest
{
    private static int passed, failed;
    private static MethodInfo compare;

    private static void Check(string left, string right, int expected)
    {
        int forward = (int)compare.Invoke(null, new object[] { left, right });
        int back = (int)compare.Invoke(null, new object[] { right, left });
        if (Math.Sign(forward) == expected && Math.Sign(back) == -expected)
        {
            passed++;
            return;
        }
        failed++;
        Console.WriteLine("FAIL " + left + " against " + right + ": " + forward + " and " + back +
            ", not " + expected);
    }

    private static int Main(string[] args)
    {
        Type engine = Assembly.LoadFrom(args[0]).GetType("Mo2RevampedSetup.SetupEngine", true);
        compare = engine.GetMethod("CompareReleaseVersions", BindingFlags.NonPublic | BindingFlags.Static);

        Check("1.0.0", "1.0.0", 0);
        Check("v1.0.0", " V1.0.0 ", 0);
        Check("1.1", "1.1.0", 0);
        Check(null, "", 0);
        Check("1.0.0", "1.0.1", -1);
        Check("1.9.0", "1.10.0", -1);
        Check("1.2.0", "1.1.9", 1);
        // a beta is older than its release, and betas go by number
        Check("1.1.0-beta.2", "1.1.0", -1);
        Check("1.1.0-beta.2", "1.1.0-beta.10", -1);
        Check("1.1.0-beta.20", "1.1.0-beta.19", 1);
        Check("1.1.0-beta", "1.1.0-beta.1", -1);
        Check("1.1.0-alpha.9", "1.1.0-beta.1", -1);
        Check("1.1.0-beta.1", "1.1.0-beta.rc", -1);
        Check("1.0.9", "1.1.0-beta.1", -1);

        Console.WriteLine("release_versions_test: " + passed + " passed, " + failed + " failed");
        return failed == 0 ? 0 : 1;
    }
}
