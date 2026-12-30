namespace VicePhoneWeb;

internal static class Program
{
    [STAThread]
    private static void Main(string[] args)
    {
        bool standalone = false;
        bool useGpu = false;
        int parentPid = 0;
        string? proxyServer = null;
        string? tiktokUrl = null;
        string? shortsUrl = null;
        string? youtubeUrl = null;
        string? testService = null;
        string? testShotPath = null;

        for (int i = 0; i < args.Length; i++)
        {
            if (args[i] == "--standalone") standalone = true;
            else if (args[i] == "--gpu") useGpu = true;
            else if (args[i].StartsWith("--parent-pid=", StringComparison.OrdinalIgnoreCase))
                int.TryParse(args[i]["--parent-pid=".Length..], out parentPid);
            else if (args[i].StartsWith("--proxy-server=", StringComparison.OrdinalIgnoreCase))
                proxyServer = args[i]["--proxy-server=".Length..];
            else if (args[i] == "--proxy-server" && i + 1 < args.Length)
                proxyServer = args[++i];
            else if (args[i].StartsWith("--tiktok-url=", StringComparison.OrdinalIgnoreCase))
                tiktokUrl = args[i]["--tiktok-url=".Length..];
            else if (args[i].StartsWith("--shorts-url=", StringComparison.OrdinalIgnoreCase))
                shortsUrl = args[i]["--shorts-url=".Length..];
            else if (args[i].StartsWith("--youtube-url=", StringComparison.OrdinalIgnoreCase))
                youtubeUrl = args[i]["--youtube-url=".Length..];
            else if (args[i] == "--test-shot" && i + 2 < args.Length)
            {
                standalone = true;
                testService = args[++i];
                testShotPath = args[++i];
            }
        }

        // Prevent multiple live instances (isolated --test-shot runs use a dedicated test SHM)
        Mutex? mutex = null;
        if (testShotPath == null)
        {
            mutex = new Mutex(true, "Local\\VicePhoneWeb_SingleInstance", out bool createdNew);
            if (!createdNew)
            {
                mutex.Dispose();
                return;
            }
        }

        try
        {
            ApplicationConfiguration.Initialize();
            string? shmName = testShotPath != null ? $"Local\\VicePhone_SHM_Test_{Environment.ProcessId}" : null;
            using var shm = new VicePhoneShm(shmName);
            using var form = new PhoneWebForm(
                shm, standalone, useGpu, parentPid, proxyServer,
                tiktokUrl, shortsUrl, youtubeUrl, testService, testShotPath);
            Application.Run(form);
        }
        finally
        {
            mutex?.Dispose();
        }
    }
}
