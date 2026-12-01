// #703 The new interface's upload list from the classic Upload menu: reads the classic menu's items
// (one per line, "type<TAB>name<TAB>label", type call / check / separator / other, as
// scripts/check/checks/newui_upload.py reads them from menu_viewer.xml) and prints the rows
// slbar::uploadRows makes of them ("row<TAB>source<TAB>enabled<TAB>line<TAB>label"), for the check to
// compare with the classic menu. Built and run by scripts/check/checks/newui_upload.py.
#include "llnewuibarlayout.h"

#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

int main(int argc, char** argv)
{
    if (argc != 2)
    {
        std::printf("usage: test_newui_upload_menu ITEMS\n");
        return 2;
    }
    std::ifstream                 in(argv[1]);
    std::vector<slmenu::TreeItem> items;
    for (std::string line; std::getline(in, line);)
    {
        const size_t a = line.find('\t'), b = a == std::string::npos ? a : line.find('\t', a + 1);
        if (b == std::string::npos)
        {
            std::printf("bad line: %s\n", line.c_str());
            return 2;
        }
        const std::string type = line.substr(0, a);
        slmenu::TreeItem  t;
        t.type  = type == "call"        ? slmenu::TreeItem::Type::Call
                  : type == "check"     ? slmenu::TreeItem::Type::Check
                  : type == "separator" ? slmenu::TreeItem::Type::Separator
                                        : slmenu::TreeItem::Type::Other;
        t.name  = line.substr(a + 1, b - a - 1);
        t.label = line.substr(b + 1);
        items.push_back(std::move(t));
    }
    for (const slbar::UploadRow& r : slbar::uploadRows(items))
        std::printf("row\t%d\t%d\t%d\t%s\n", r.source, r.enabled ? 1 : 0, r.line ? 1 : 0, r.label.c_str());
    return 0;
}
