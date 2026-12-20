# Compila cada tecnica de los .effect con el compilador HLSL de Windows, sin abrir OBS.
# No sustituye al parser de OBS: solo detecta errores de HLSL y cuenta instrucciones.
$ErrorActionPreference = 'Stop'
Add-Type @'
using System; using System.Runtime.InteropServices; using System.Text;
[ComImport, Guid("8BA5FB08-5195-40e2-AC58-0D989C3A0102"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
public interface IBlob { [PreserveSig] IntPtr GetPtr(); [PreserveSig] IntPtr GetSize(); }
public static class Hlsl {
  [DllImport("d3dcompiler_47.dll")] static extern int D3DCompile(byte[] s, IntPtr n, string f, IntPtr d, IntPtr i, string e, string t, uint a, uint b, out IBlob c, out IBlob err);
  [DllImport("d3dcompiler_47.dll")] static extern int D3DDisassemble(IntPtr p, IntPtr n, uint f, string c, out IBlob o);
  static string Txt(IBlob b) { return Marshal.PtrToStringAnsi(b.GetPtr(), (int)b.GetSize()).TrimEnd('\0'); }
  public static string Compilar(string src, string entrada, string perfil) {
    byte[] s = Encoding.ASCII.GetBytes(src); IBlob c, e, d;
    if (D3DCompile(s, (IntPtr)s.Length, entrada, IntPtr.Zero, IntPtr.Zero, entrada, perfil, 1u << 15, 0, out c, out e) < 0) return "ERROR " + Txt(e);
    D3DDisassemble(c.GetPtr(), c.GetSize(), 0, null, out d); return Txt(d);
  }
}
'@
$fallos = 0; $total = 0
foreach ($f in Get-ChildItem "$PSScriptRoot\neofx-*\data\*.effect") {
    $txt = [IO.File]::ReadAllText($f.FullName)
    $hlsl = $txt -replace '(?m)^\s*//.*$', '' -replace 'technique\s+\w+\s*\{\s*pass\s*\{[^}]*\}\s*\}', '' -replace 'texture2d', 'Texture2D' `
        -replace '(?s)sampler_state\s+(\w+)\s*\{.*?\};', 'SamplerState $1;' -replace ': POSITION', ': SV_Position' -replace ': TARGET', ': SV_Target'
    $entradas = [regex]::Matches($txt, '(vertex|pixel)_shader\s*=\s*(\w+)') | ForEach-Object { $_.Groups[2].Value } | Select-Object -Unique
    foreach ($e in $entradas) {
        $total++
        $r = [Hlsl]::Compilar($hlsl, $e, $(if ($e -like 'VS*') { 'vs_4_0' } else { 'ps_4_0' }))
        if ($r.StartsWith('ERROR')) { $fallos++; "FALLO $($f.Name) ${e}: $r" }
        else { '{0,-22} {1,-12} {2}' -f $f.Name, $e, ([regex]::Match($r, 'Approximately \d+ instruction').Value) }
    }
}
if (-not $total) { throw 'No se encontro ningun shader' }
"$($total - $fallos)/$total correctos"
exit $fallos
