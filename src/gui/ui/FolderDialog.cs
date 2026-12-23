using System;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Interop;

namespace Keel.Manager
{
    /// <summary>Windows' own window for choosing a folder; WPF on .NET Framework does not offer it.</summary>
    static class FolderDialog
    {
        const uint PickFolders = 0x20, FileSystemOnly = 0x40, MustExist = 0x800, FileSystemPath = 0x80058000;

        /// <summary>Null if the player changed their mind.</summary>
        public static string? Show(Window owner, string title)
        {
            var d = (IFileOpenDialog)new FileOpenDialog();
            try
            {
                d.GetOptions(out var o);
                d.SetOptions(o | PickFolders | FileSystemOnly | MustExist);
                d.SetTitle(title);
                if (d.Show(new WindowInteropHelper(owner).Handle) != 0) return null;
                d.GetResult(out var item);
                item.GetDisplayName(FileSystemPath, out var path);
                return path;
            }
            finally
            {
                Marshal.ReleaseComObject(d);
            }
        }

        [ComImport, Guid("DC1C5A9C-E88A-4dde-A5A1-60F82A20AEF7")]
        class FileOpenDialog
        {
        }

        // The order of the methods is the interface; unused ones only hold their place.
        [ComImport, Guid("42f85136-db7e-439c-85f1-e4075d135fc8"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
        interface IFileOpenDialog
        {
            [PreserveSig]
            int Show(IntPtr owner);
            void SetFileTypes(uint count, IntPtr types);
            void SetFileTypeIndex(uint index);
            void GetFileTypeIndex(out uint index);
            void Advise(IntPtr events, out uint cookie);
            void Unadvise(uint cookie);
            void SetOptions(uint options);
            void GetOptions(out uint options);
            void SetDefaultFolder(IShellItem item);
            void SetFolder(IShellItem item);
            void GetFolder(out IShellItem item);
            void GetCurrentSelection(out IShellItem item);
            void SetFileName([MarshalAs(UnmanagedType.LPWStr)] string name);
            void GetFileName([MarshalAs(UnmanagedType.LPWStr)] out string name);
            void SetTitle([MarshalAs(UnmanagedType.LPWStr)] string title);
            void SetOkButtonLabel([MarshalAs(UnmanagedType.LPWStr)] string text);
            void SetFileNameLabel([MarshalAs(UnmanagedType.LPWStr)] string text);
            void GetResult(out IShellItem item);
        }

        [ComImport, Guid("43826D1E-E718-42EE-BC55-A1E261C37BFE"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
        interface IShellItem
        {
            void BindToHandler(IntPtr context, ref Guid handler, ref Guid id, out IntPtr result);
            void GetParent(out IShellItem parent);
            void GetDisplayName(uint form, [MarshalAs(UnmanagedType.LPWStr)] out string name);
        }
    }
}
