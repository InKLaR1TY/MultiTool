import gzip
import io
import os
import pathlib
import random
import struct
import subprocess
import tempfile
import zipfile
import zlib

target = os.path.join(os.path.dirname(os.path.abspath(__file__)), "fixtures")


def save(name, data):
    with open(os.path.join(target, name), "wb") as file:
        file.write(data)


def make_text():
    source = random.Random(1)
    words = "файл таблица строка архив книга the file table row archive book size 2026 0,25 <b> </b>".split()
    lines = [" ".join(source.choice(words) for _ in range(source.randint(3, 14))) for _ in range(300)]
    return "\n".join(lines).encode("utf-8")


text = make_text()
save("sample.txt", text)
buffer = io.BytesIO()
with gzip.GzipFile("sample.txt", "wb", 6, buffer, 1700000000) as file:
    file.write(text)
save("sample.gz", buffer.getvalue())
save("sample1.zz", zlib.compress(text, 1))
save("sample9.zz", zlib.compress(text, 9))

files = {
    "Привет.txt": "Привет, мир!\r\n".encode("utf-8") * 20,
    "Папка/Отчёт 2026.txt": "Итого: 100 руб.\n".encode("cp1251") * 30,
    "Папка/Подпапка/данные.csv": "Имя;Сумма\nИван;0015\n".encode("utf-8"),
    "readme.txt": b"plain text\n" * 10,
}


def raw_names_zip(encoding):
    data = io.BytesIO()
    with zipfile.ZipFile(data, "w", zipfile.ZIP_DEFLATED) as archive:
        for index, content in enumerate(files.values()):
            info = zipfile.ZipInfo("entry%d" % index, (2024, 3, 5, 10, 20, 30))
            info.compress_type = zipfile.ZIP_DEFLATED
            info.create_system = 0
            archive.writestr(info, content)
    result = data.getvalue()
    names = [name.encode(encoding) for name in files]
    return rename_entries(result, names)


def rename_entries(data, names):
    source = zipfile.ZipFile(io.BytesIO(data))
    output = bytearray()
    central = bytearray()
    for info, name in zip(source.infolist(), names):
        start = info.header_offset
        size = 30 + len(info.filename) + info.compress_size
        header = bytearray(data[start:start + 30])
        header[26:28] = struct.pack("<H", len(name))
        offset = len(output)
        output += header + name + data[start + 30 + len(info.filename):start + size]
        date = (info.date_time[0] - 1980) << 9 | info.date_time[1] << 5 | info.date_time[2]
        time = info.date_time[3] << 11 | info.date_time[4] << 5 | info.date_time[5] // 2
        central += struct.pack("<IHHHHHHIIIHHHHHII", 0x02014B50, 20, 20, 0, info.compress_type, time, date, info.CRC,
            info.compress_size, info.file_size, len(name), 0, 0, 0, 0, 0x20, offset) + name
    start = len(output)
    return bytes(output + central + struct.pack("<IHHHHIIH", 0x06054B50, 0, 0, len(names), len(names), len(central), start, 0))


class Unseekable(io.RawIOBase):
    def __init__(self):
        self.data = bytearray()

    def writable(self):
        return True

    def write(self, part):
        self.data += bytes(part)
        return len(part)


def python_zip():
    stream = Unseekable()
    with zipfile.ZipFile(stream, "w", zipfile.ZIP_DEFLATED) as archive:
        for name, content in files.items():
            info = zipfile.ZipInfo(name, (2024, 3, 5, 10, 20, 30))
            info.compress_type = zipfile.ZIP_DEFLATED
            with archive.open(info, "w", force_zip64=True) as entry:
                entry.write(content)
        archive.writestr("пустая/", b"")
    return bytes(stream.data)


def special_zip(entries):
    data = io.BytesIO()
    with zipfile.ZipFile(data, "w", zipfile.ZIP_STORED) as archive:
        for name, content, mode in entries:
            info = zipfile.ZipInfo("x", (2024, 3, 5, 10, 20, 30))
            info.filename = name
            info.create_system = 3
            info.external_attr = mode << 16
            archive.writestr(info, content)
    return data.getvalue()


def run(*command, **options):
    subprocess.run([str(part) for part in command], check=True, stdout=subprocess.DEVNULL, **options)


def tool_zips(folder):
    root = os.path.join(folder, "source")
    for name, content in files.items():
        path = os.path.join(root, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as file:
            file.write(content)
        os.utime(path, (1700000000, 1700000000))
    system = os.path.join(os.environ["SystemRoot"], "System32")
    run(os.path.join(system, "tar.exe"), "-a", "-cf", os.path.join(target, "tar.zip"), "-C", root, *files)
    output = os.path.join(target, "dotnet.zip")
    if os.path.exists(output):
        os.remove(output)
    run("powershell", "-NoProfile", "-Command",
        "Add-Type -A System.IO.Compression.FileSystem;[IO.Compression.ZipFile]::CreateFromDirectory('%s','%s')" % (root, output))
    winrar = r"C:\Program Files\WinRAR\WinRAR.exe"
    if os.path.exists(winrar):
        for name, extra in (("winrar.zip", []), ("winrar_locked.zip", ["-ptest"])):
            output = os.path.join(target, name)
            if os.path.exists(output):
                os.remove(output)
            run(winrar, "a", "-afzip", "-ibck", "-inul", "-cfg-", "-r", *extra, output, "*", cwd=root)
    office = r"C:\Program Files\LibreOffice\program\soffice.com"
    if os.path.exists(office):
        page = os.path.join(folder, "letter.html")
        with open(page, "w", encoding="utf-8") as file:
            file.write("<meta charset=utf-8><h1>Договор № 5</h1><p>Первый абзац &amp; текст.</p><table border=1><tr><td>Имя<td>100</table>")
        table = os.path.join(folder, "table.csv")
        with open(table, "w", encoding="utf-8") as file:
            file.write("Имя,Код\nИван,15\n")
        profile = "-env:UserInstallation=" + pathlib.Path(folder, "profile").as_uri()
        run(office, profile, "--headless", "--convert-to", "docx:Office Open XML Text", "--infilter=HTML (StarWriter)", "--outdir", target, page)
        run(office, profile, "--headless", "--convert-to", "odt", "--infilter=HTML (StarWriter)", "--outdir", target, page)
        run(office, profile, "--headless", "--convert-to", "xlsx", "--infilter=CSV:44,34,76", "--outdir", target, table)


save("python.zip", python_zip())
save("names866.zip", raw_names_zip("cp866"))
save("names1251.zip", raw_names_zip("cp1251"))
save("names437.zip", rename_entries(raw_names_zip("cp866"), ["Übergröße.txt".encode("cp437"), "café/naïve.txt".encode("cp437"), b"a.txt", b"b.txt"]))
save("links.zip", special_zip([("ok.txt", b"ok", 0o100644), ("link", b"../outside", 0o120777)]))
for index, name in enumerate(["../evil.txt", "/evil.txt", "C:/evil.txt", "a/../../evil.txt", "..\\evil.txt", "\\\\server\\share\\evil.txt"]):
    save("unsafe%d.zip" % index, special_zip([("ok.txt", b"ok", 0o100644), (name, b"evil", 0o100644)]))
with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as folder:
    tool_zips(folder)
