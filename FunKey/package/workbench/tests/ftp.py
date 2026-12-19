"""Run against a test build confined to a new, disposable FAT directory."""
import ftplib
import io
import sys


def check(host, password):
    def connect():
        client = ftplib.FTP(timeout=8)
        client.connect(host, 2121)
        return client

    with connect() as client:
        try:
            client.login("t113boy", "incorrect")
        except ftplib.error_perm as err:
            assert str(err).startswith("530")
        else:
            raise AssertionError("Unexpected login")
    with connect() as client:
        client.login("t113boy", password)
        assert client.pwd() == "/"
        client.cwd("..")
        assert client.pwd() == "/"
        assert not client.nlst()
        client.mkd("Test 資料")
        client.cwd("Test 資料")
        payload = bytes(range(256)) * 4096
        client.storbinary("STOR sample file.bin", io.BytesIO(payload))
        assert client.size("sample file.bin") == len(payload)
        assert client.nlst() == ["sample file.bin"]
        lines = []
        client.retrlines("LIST", lines.append)
        assert lines[0].endswith("sample file.bin")
        client.rename("sample file.bin", "renamed.bin")
        with connect() as second:
            second.login("t113boy", password)
            result = io.BytesIO()
            second.retrbinary("RETR /Test 資料/renamed.bin", result.write)
            assert result.getvalue() == payload
            result = io.BytesIO()
            second.retrbinary("RETR /Test 資料/renamed.bin", result.write, rest=123)
            assert result.getvalue() == payload[123:]
            second.quit()
        client.delete("renamed.bin")
        client.cwd("..")
        client.rmd("Test 資料")
        assert not client.nlst()
        client.quit()
    print("FTP login, root, UTF-8, directory listing, rename, 1 MiB round trip and resume passed")


if __name__ == "__main__":
    check(sys.argv[1], input())
