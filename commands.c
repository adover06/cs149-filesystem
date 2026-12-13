#include <stdio.h>
#include <string.h>
#include <limits.h>
#include "filesystem.h"

//finds file or folder by name in a directory
static int findIn(int dir, const char *name, int *sec, int *idx)
{
    int s = dir, i;

    while (1) {
        for (i = 0; i < DIR_ENTRIES; i++) {
            if (sector[s].directory.dir[i].type != 'F' &&
                strcmp(sector[s].directory.dir[i].name, name) == 0) {
                *sec = s;
                *idx = i;
                return 0;
            }
        }
        if (sector[s].directory.frwd <= 0)
            break;
        s = sector[s].directory.frwd;
    }
    return -1;
}

//finds empty directory entry, adding a new sector if directory is full
static int freeEntry(int *sec, int *idx)
{
    int s = curDir, i, n;

    while (1) {
        if (sector[s].directory.free > 0) {
            for (i = 0; i < DIR_ENTRIES; i++) {
                if (sector[s].directory.dir[i].type == 'F') {
                    *sec = s;
                    *idx = i;
                    return 0;
                }
            }
        }
        if (sector[s].directory.frwd <= 0)
            break;
        s = sector[s].directory.frwd;
    }

    n = Remove();
    if (n < 0)
        return -1;
    initDir(n, s);
    sector[s].directory.frwd = n;
    *sec = n;
    *idx = 0;
    return 0;
}

//finds a data sector of a file
static int fileSector(int ds, int di, int k, int grow)
{
    int s = sector[ds].directory.dir[di].link;
    int n;

    if (s == 0) {
        if (!grow)
            return -1;
        s = Remove();
        if (s < 0)
            return -1;
        sector[ds].directory.dir[di].link = s;
    }

    while (k > 0) {
        if (sector[s].data.frwdf == 0) {
            if (!grow)
                return -1;
            n = Remove();
            if (n < 0)
                return -1;
            sector[n].data.backf = s;
            sector[s].data.frwdf = n;
        }
        s = sector[s].data.frwdf;
        k--;
    }
    return s;
}

//find parent folder
static int parentOf(int dir, int d)
{
    int s = dir, i, p;

    while (1) {
        for (i = 0; i < DIR_ENTRIES; i++) {
            if (sector[s].directory.dir[i].type == 'D') {
                if (sector[s].directory.dir[i].link == d)
                    return dir;
                p = parentOf(sector[s].directory.dir[i].link, d);
                if (p >= 0)
                    return p;
            }
        }
        if (sector[s].directory.frwd <= 0)
            break;
        s = sector[s].directory.frwd;
    }
    return -1;
}

//create file or folder
int fsCreate(char type, const char *name)
{
    int sec, idx, d = 0;

    if (type != 'U' && type != 'D')
        return -1;
    if (name == NULL || strlen(name) == 0 || strlen(name) > NAME_LEN)
        return -1;
    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0)
        return -1;
    if (findIn(curDir, name, &sec, &idx) == 0)
        return -1;

    if (type == 'D') {
        d = Remove();
        if (d < 0)
            return -1;
        initDir(d, 0);
    }

    if (freeEntry(&sec, &idx) < 0) {
        if (d > 0)
            Insert(d);
        return -1;
    }

    sector[sec].directory.dir[idx].type = type;
    strcpy(sector[sec].directory.dir[idx].name, name);
    sector[sec].directory.dir[idx].link = d;
    sector[sec].directory.dir[idx].size = 0;
    sector[sec].directory.free--;
    return 0;
}

//delete file or empty folder
int fsDelete(const char *name)
{
    int sec, idx, s, next, i;

    if (findIn(curDir, name, &sec, &idx) < 0)
        return -1;

    if (sector[sec].directory.dir[idx].type == 'U') {
        if (openF.isOpen && openF.dirSector == sec && openF.entry == idx)
            openF.isOpen = 0;

        s = sector[sec].directory.dir[idx].link;
        while (s != 0) {
            next = sector[s].data.frwdf;
            Insert(s);
            s = next;
        }
    } else {
        s = sector[sec].directory.dir[idx].link;
        while (1) {
            for (i = 0; i < DIR_ENTRIES; i++)
                if (sector[s].directory.dir[i].type != 'F')
                    return -1;
            if (sector[s].directory.frwd <= 0)
                break;
            s = sector[s].directory.frwd;
        }
        s = sector[sec].directory.dir[idx].link;
        while (s > 0) {
            next = sector[s].directory.frwd;
            Insert(s);
            s = next;
        }
    }

    sector[sec].directory.dir[idx].type = 'F';
    sector[sec].directory.dir[idx].name[0] = '\0';
    sector[sec].directory.dir[idx].link = 0;
    sector[sec].directory.dir[idx].size = 0;
    sector[sec].directory.free++;
    return 0;
}

//open a file
int fsOpen(char mode, const char *name)
{
    int sec, idx;

    if (mode != 'I' && mode != 'O' && mode != 'U')
        return -1;
    if (findIn(curDir, name, &sec, &idx) < 0)
        return -1;
    if (sector[sec].directory.dir[idx].type != 'U')
        return -1;

    openF.isOpen = 1;
    openF.dirSector = sec;
    openF.entry = idx;
    openF.mode = mode;
    if (mode == 'O')
        openF.pos = sector[sec].directory.dir[idx].size;
    else
        openF.pos = 0;
    return 0;
}

//close file
int fsClose(void)
{
    if (!openF.isOpen)
        return -1;
    openF.isOpen = 0;
    openF.pos = 0;
    return 0;
}

//read bytes from the file
int fsRead(int n, char *buf)
{
    int size, got = 0, s, off, chunk;

    if (!openF.isOpen || openF.mode == 'O' || n < 0)
        return -1;

    size = sector[openF.dirSector].directory.dir[openF.entry].size;
    if (n > size - openF.pos)
        n = size - openF.pos;

    while (got < n) {
        s = fileSector(openF.dirSector, openF.entry, openF.pos / DATA_BYTES, 0);
        if (s < 0)
            break;
        off = openF.pos % DATA_BYTES;
        chunk = DATA_BYTES - off;
        if (chunk > n - got)
            chunk = n - got;
        memcpy(buf + got, sector[s].data.userdata + off, chunk);
        got += chunk;
        openF.pos += chunk;
    }
    return got;
}

//write bytes to the file
int fsWrite(int n, const char *data)
{
    int done = 0, s, off, chunk;
    int ds = openF.dirSector, di = openF.entry;

    if (!openF.isOpen || openF.mode == 'I' || n < 0)
        return -1;

    if (openF.mode == 'O')
        openF.pos = sector[ds].directory.dir[di].size;

    if (n > SHRT_MAX - openF.pos)
        n = SHRT_MAX - openF.pos;

    while (done < n) {
        s = fileSector(ds, di, openF.pos / DATA_BYTES, 1);
        if (s < 0)
            break;
        off = openF.pos % DATA_BYTES;
        chunk = DATA_BYTES - off;
        if (chunk > n - done)
            chunk = n - done;
        memcpy(sector[s].data.userdata + off, data + done, chunk);
        done += chunk;
        openF.pos += chunk;
        if (openF.pos > sector[ds].directory.dir[di].size)
            sector[ds].directory.dir[di].size = openF.pos;
    }
    return done;
}

//move position in the file
int fsSeek(int pos)
{
    if (!openF.isOpen || openF.mode == 'O')
        return -1;
    if (pos < 0 || pos > sector[openF.dirSector].directory.dir[openF.entry].size)
        return -1;
    openF.pos = pos;
    return 0;
}

//list files and folders
void fsDir(void)
{
    int s = curDir, i, count = 0;

    while (1) {
        for (i = 0; i < DIR_ENTRIES; i++) {
            if (sector[s].directory.dir[i].type != 'F') {
                printf("  %c  %-8s  %d\n", sector[s].directory.dir[i].type,
                       sector[s].directory.dir[i].name,
                       sector[s].directory.dir[i].size);
                count++;
            }
        }
        if (sector[s].directory.frwd <= 0)
            break;
        s = sector[s].directory.frwd;
    }
    if (count == 0)
        printf("  (empty)\n");
}

//change folder
int fsCd(const char *name)
{
    int sec, idx, p;

    if (strcmp(name, "..") == 0) {
        if (curDir == 0)
            return 0;
        p = parentOf(0, curDir);
        if (p < 0)
            return -1;
        curDir = p;
        return 0;
    }

    if (findIn(curDir, name, &sec, &idx) < 0)
        return -1;
    if (sector[sec].directory.dir[idx].type != 'D')
        return -1;
    curDir = sector[sec].directory.dir[idx].link;
    return 0;
}

//go to root folder
void fsRoot(void)
{
    curDir = 0;
}