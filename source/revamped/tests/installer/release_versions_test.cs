// MO2 Revamped: the installer's version comparison, which decides whether a setup
// updates a folder or would put an older version over it (not shipped). The
// installer's sources are compiled into a library beside this program; pure decisions are
// checked without running setup. Build and run: coverage.ps1 -Only own in ..\cpp.
using System;
using System.Reflection;
using System.Security.Principal;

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

    private static void Expect(bool ok, string what)
    {
        if (ok)
        {
            passed++;
            return;
        }
        failed++;
        Console.WriteLine("FAIL " + what);
    }

    private static int Main(string[] args)
    {
        Type engine = Assembly.LoadFrom(args[0]).GetType("Mo2RevampedSetup.SetupEngine", true);
        compare = engine.GetMethod("CompareReleaseVersions", BindingFlags.NonPublic | BindingFlags.Static);

        MethodInfo same = engine.GetMethod("SameMigrationUser", BindingFlags.NonPublic | BindingFlags.Static);
        var user = new SecurityIdentifier("S-1-5-21-1-2-3-1000");
        var other = new SecurityIdentifier("S-1-5-21-1-2-3-1001");
        Expect((bool)same.Invoke(null, new object[] { user, new SecurityIdentifier(user.Value) }), "same session user");
        Expect(!(bool)same.Invoke(null, new object[] { user, other }), "different account");
        Expect(!(bool)same.Invoke(null, new object[] { null, other }), "missing session account");
        Expect(!(bool)same.Invoke(null, new object[] { user, null }), "missing token account");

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

        // from the published beta 18 to 2.0.0
        Check("2.0.0", "1.1.0-beta.18", 1);
        Check("2.0.0-rc.1", "1.1.0-beta.20", 1);
        Check("2.0.0-rc.1", "1.1.0-beta.21", 1);
        Check("2.0.0-rc.1", "2.0.0-dev.1", 1);
        Check("v2.0.0-rc.1", "2.0.0-rc.1", 0);
        Check("2.0.0-rc.1", "2.0.0-rc.2", -1);
        Check("2.0.0-rc.2", "2.0.0-rc.3", -1);
        Check("2.0.0-rc.3", "2.0.0-rc.4", -1);
        Check("2.0.0-rc.4", "2.0.0-rc.5", -1);
        Check("2.0.0-rc.6", "2.0.0-rc.7", -1);
        Check("2.0.0-rc.7", "2.0.0", -1);
        Check("2.0.0", "2.0.0-rc.1", 1);
        Check("v2.0.0", "2.0.0", 0);
        Check("2.0", "2.0.0", 0);
        Check("2.0.0-beta.10", "2.0.0-beta.9", 1);

        // an update removes Qt's OpenSSL backend, which earlier releases shipped (MO 2403:
        // signing in to Nexus failed with an SSL error; Windows' own TLS works), also
        // where no install manifest lists it
        MethodInfo obsolete = engine.GetMethod("ObsoleteProgramFiles", BindingFlags.NonPublic | BindingFlags.Static);
        string folder = System.IO.Path.Combine(System.IO.Path.GetTempPath(), "mo2r-obsolete-" + Guid.NewGuid().ToString("N"));
        System.IO.Directory.CreateDirectory(System.IO.Path.Combine(folder, @"dlls\tls"));
        try
        {
            var none = (System.Collections.Generic.List<string>)obsolete.Invoke(null, new object[] { folder });
            Expect(!none.Contains(@"dlls\tls\qopensslbackend.dll"), "no OpenSSL backend: nothing to remove");
            System.IO.File.WriteAllText(System.IO.Path.Combine(folder, @"dlls\tls\qopensslbackend.dll"), "x");
            System.IO.File.WriteAllText(System.IO.Path.Combine(folder, @"dlls\tls\qschannelbackend.dll"), "x");
            var found = (System.Collections.Generic.List<string>)obsolete.Invoke(null, new object[] { folder });
            Expect(found.Contains(@"dlls\tls\qopensslbackend.dll"), "the OpenSSL backend is removed");
            Expect(!found.Contains(@"dlls\tls\qschannelbackend.dll"), "Schannel's backend stays");
        }
        finally
        {
            System.IO.Directory.Delete(folder, true);
        }

        Console.WriteLine("release_versions_test: " + passed + " passed, " + failed + " failed");
        return failed == 0 ? 0 : 1;
    }
}
