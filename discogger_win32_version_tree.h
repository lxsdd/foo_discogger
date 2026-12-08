#pragma once
#include <climits>
#include <cstddef>
#include <windows.h>
#include <commctrl.h>

namespace discogger_tree {
// This adapter uses the existing TreeView callback text/image convention.
// All ownership/identity admission remains in the caller and portable plan.
class win32_version_tree {
public:
    using handle_type=HTREEITEM;
    explicit win32_version_tree(HWND tree) noexcept : tree_(tree) {}
    std::size_t count() const { return TreeView_GetCount(tree_); }
    HTREEITEM root() const { return TreeView_GetRoot(tree_); }
    HTREEITEM child(HTREEITEM h) const { return TreeView_GetChild(tree_,h); }
    HTREEITEM sibling(HTREEITEM h) const { return TreeView_GetNextSibling(tree_,h); }
    HTREEITEM parent(HTREEITEM h) const { return TreeView_GetParent(tree_,h); }
    bool key(HTREEITEM h,int& result) const {
        if (!h || !::IsWindow(tree_)) return false;
        TVITEM item{};
        item.mask=TVIF_PARAM;
        item.hItem=h;
        if (!TreeView_GetItem(tree_,&item) || item.lParam<0 ||
            static_cast<unsigned long long>(item.lParam)>static_cast<unsigned long long>(INT_MAX))
            return false;
        result=static_cast<int>(item.lParam);
        return true;
    }
    bool erase(HTREEITEM h) const {
        return h && ::IsWindow(tree_) && TreeView_DeleteItem(tree_,h)!=FALSE;
    }
    HTREEITEM append(HTREEITEM owner,int key,bool traced,int tracer_image) const {
        if (!owner || key<0 || !::IsWindow(tree_)) return nullptr;
        TVINSERTSTRUCT item{};
        item.hParent=owner;
        item.hInsertAfter=TVI_LAST;
        item.item.mask=TVIF_TEXT|TVIF_IMAGE|TVIF_SELECTEDIMAGE|TVIF_CHILDREN|TVIF_PARAM|TVIF_STATE;
        item.item.pszText=LPSTR_TEXTCALLBACK;
        item.item.lParam=key;
        item.item.cChildren=0;
        item.item.iImage=traced?tracer_image:-1;
        item.item.iSelectedImage=traced?tracer_image:-1;
        if (traced) {
            item.item.state=TVIS_BOLD;
            item.item.stateMask=TVIS_BOLD;
        }
        return TreeView_InsertItem(tree_,&item);
    }
private:
    HWND tree_;
};
} // namespace discogger_tree
