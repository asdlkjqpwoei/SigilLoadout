using System.Reflection;
using System.Runtime.InteropServices;
using gbfrelink.utility.manager.Interfaces;
using Reloaded.Mod.Interfaces;
using Reloaded.Mod.Interfaces.Internal;

public class Mod : IMod
{
	protected const string ModId = "GBFR.SigilLoadout";
	protected const string NativeName = "SigilLoadout.Game.dll";

	public Mod()
	{
		Read = ReadTable;
		Release = Marshal.FreeHGlobal;
		Store = StoreTable;
		Commit = CommitTables;
		Logging = Log;
		Disposing = Dispose;
	}

	public bool CanSuspend() { return false; }
	public bool CanUnload() { return false; }
	public void Resume() { }
	public void Start(IModLoaderV1 LoaderApi) { Initialize(LoaderApi); }
	public void StartEx(IModLoaderV1 LoaderApi, IModConfigV1 Config) { Initialize(LoaderApi); }
	public void Suspend() { }
	public void Unload() { Dispose(); }

	public Action Disposing { get; }

	protected void Dispose()
	{
		if (Loader is not null)
		{
			Loader.OnModLoaderInitialized -= OnReady;
		}

		if (Started)
		{
			SLW_Stop();
			Started = false;
		}

		lock (LogGuard)
		{
			FileLog?.Dispose();
			FileLog = null;
		}
	}

	protected void Initialize(IModLoaderV1 LoaderApi)
	{
		if (Interlocked.Exchange(ref Initialized, 1) != 0)
		{
			return;
		}

		Loader = (IModLoader)LoaderApi;
		ModFolder = Loader.GetDirectoryForModId(ModId);
		Logger = (ILogger)Loader.GetLogger();
		OpenFileLog();
		NativeLibrary.SetDllImportResolver(typeof(Mod).Assembly, ResolveLibrary);
		try
		{
			SLW_Initialize(Logging);
			Loader.OnModLoaderInitialized += OnReady;
		}
		catch (Exception Error)
		{
			LogText(Error.ToString());
		}
	}

	protected void OpenFileLog()
	{
		try
		{
			string PathName = Path.Combine(ModFolder!, ModId + ".log");
			FileInfo Info = new(PathName);
			if (Info.Exists && Info.Length > 1024 * 1024)
			{
				File.Move(PathName, PathName + ".1", true);
			}

			FileLog = new StreamWriter(PathName, append: true) { AutoFlush = true };
			FileLog.WriteLine($"Session started at {DateTimeOffset.Now:O}");
		}
		catch
		{
		}
	}

	protected void OnReady()
	{
		if (Loader is null || ModFolder is null || Started)
		{
			return;
		}

		try
		{
			if (!Loader.GetController<IDataManager>().TryGetTarget(out Manager))
			{
				LogText("Granblue Utility Manager did not provide IDataManager.");
			}

			Started = SLW_Start(ModFolder, Read, Release, Store, Commit) != 0;
		}
		catch (Exception Error)
		{
			LogText(Error.ToString());
		}
	}

	protected int CommitTables()
	{
		try
		{
			if (Manager is null)
			{
				return 0;
			}

			Manager.UpdateIndex();
			return 1;
		}
		catch (Exception Error)
		{
			LogText(Error.ToString());
			return 0;
		}
	}

	protected void Log(nint Message)
	{
		LogText(Marshal.PtrToStringUTF8(Message) ?? string.Empty);
	}

	protected void LogText(string Message)
	{
		try
		{
			lock (LogGuard)
			{
				FileLog?.WriteLine(Message);
			}

			Logger?.WriteLine("[" + ModId + "] " + Message);
		}
		catch
		{
		}
	}

	protected nint ReadTable(nint Name, out uint Size)
	{
		Size = 0;
		if (Manager is null)
		{
			return 0;
		}

		nint Buffer = 0;
		try
		{
			string Path = Marshal.PtrToStringUTF8(Name) ?? throw new InvalidDataException("Missing table name.");
			byte[] Bytes = Manager.GetModdedOrAchiveFile(Path);
			if (Bytes is null || Bytes.Length == 0)
			{
				return 0;
			}

			Buffer = Marshal.AllocHGlobal(Bytes.Length);
			Marshal.Copy(Bytes, 0, Buffer, Bytes.Length);
			Size = (uint)Bytes.Length;
			return Buffer;
		}
		catch (Exception Error)
		{
			if (Buffer != 0)
			{
				Marshal.FreeHGlobal(Buffer);
			}

			LogText(Error.ToString());
			return 0;
		}
	}

	protected nint ResolveLibrary(string Name, Assembly Assembly, DllImportSearchPath? SearchPath)
	{
		return Name == NativeName && ModFolder is not null
			? NativeLibrary.Load(Path.Combine(ModFolder, Name))
			: 0;
	}

	protected int StoreTable(nint Name, nint Data, uint Size)
	{
		if (Manager is null)
		{
			return 0;
		}

		try
		{
			string Path = Marshal.PtrToStringUTF8(Name) ?? throw new InvalidDataException("Missing table name.");
			byte[] Bytes = new byte[checked((int)Size)];
			Marshal.Copy(Data, Bytes, 0, Bytes.Length);
			Manager.AddOrUpdateExternalFile(Path, Bytes);
			return 1;
		}
		catch (Exception Error)
		{
			LogText(Error.ToString());
			return 0;
		}
	}

	[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
	protected delegate nint ReadFunction(nint Name, out uint Size);

	[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
	protected delegate void ReleaseFunction(nint Bytes);

	[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
	protected delegate int StoreFunction(nint Name, nint Bytes, uint Size);

	[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
	protected delegate int CommitFunction();

	[UnmanagedFunctionPointer(CallingConvention.Cdecl)]
	protected delegate void LogFunction(nint Text);

	[DllImport(NativeName, ExactSpelling = true, CallingConvention = CallingConvention.Cdecl)]
	protected static extern void SLW_Initialize(LogFunction Log);

	[DllImport(NativeName, ExactSpelling = true, CharSet = CharSet.Unicode, CallingConvention = CallingConvention.Cdecl)]
	protected static extern int SLW_Start(string Directory, ReadFunction Read, ReleaseFunction Release, StoreFunction Store, CommitFunction Commit);

	[DllImport(NativeName, ExactSpelling = true, CallingConvention = CallingConvention.Cdecl)]
	protected static extern void SLW_Stop();

	private readonly object LogGuard = new();
	private StreamWriter? FileLog;
	private IModLoader? Loader;
	private ILogger? Logger;
	private IDataManager? Manager;
	private string? ModFolder;
	private int Initialized;
	private bool Started;
	private readonly ReadFunction Read;
	private readonly ReleaseFunction Release;
	private readonly StoreFunction Store;
	private readonly CommitFunction Commit;
	private readonly LogFunction Logging;
}
