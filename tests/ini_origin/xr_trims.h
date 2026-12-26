#pragma once
int _GetItemCount(LPCSTR, char separator = ',');
LPSTR _GetItem(LPCSTR, int, LPSTR, u32 const dst_size, char separator = ',', LPCSTR = "", bool trim = true);
template <int count> LPSTR _GetItem(LPCSTR src, int index, char (&dst)[count], char separator = ',', LPCSTR def = "", bool trim = true) { return _GetItem(src, index, dst, count, separator, def, trim); }
LPSTR _Trim(LPSTR str);
LPSTR _TrimLeft(LPSTR str);
LPSTR _TrimRight(LPSTR str);
