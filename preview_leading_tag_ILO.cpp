#include "stdafx.h"

#include "utils.h"
#include "preview_leading_tag_dialog.h"
#include "preview_leading_tag_ILO.h"
#include "discogger_preview_restore.h"
#include <stdexcept>
#include <string>

const int kDataCol = 2;
const int kOriginalCol = 3;
const int kPlanCol = 4;

void ILOD_preview_leading::CopyFromOriginal() {
    // A tag may store one shared original value or one value per visible
    // mapped track. Copy the *values*, not a pointer to the array container.
    // Reject missing or stale shapes without changing the approved preview.
    const auto committed = ilo_get_committed_result();
    if (!m_ptag_result || !committed || !ilo_get_uilist() ||
        !m_ptag_result->tag_entry || m_ptag_result->tag_entry->freeze_tag_name) return;
    const size_t visible_tracks = ilo_get_vtracks_desc().size();
    if (!discogger_preview::restore_original_values(
            m_ptag_result->value, m_ptag_result->old_value, visible_tracks))
        return;
    m_draft_dirty = !tag_preview_values_equal(*committed, *m_ptag_result);
    ilo_get_uilist()->UpdateItemsAll();
}

void ILOD_preview_leading::TriggerAction() {
    auto* list = ilo_get_uilist();
    if (!list || !list->GetSelectedCount()) return;
    const size_t item = list->GetFirstSelected();
    if (item >= list->GetItemCount()) return;
    // Use the real owner-data list context, not a reinterpretation of
    // this unrelated IListControlOwnerDataSource base.
    listItemAction(list, item);
}

size_t ILOD_preview_leading::listGetItemCount(ctx_t ctx) {
	return ilo_get_committed_result() ? ilo_get_vtracks_desc().size() : 0;
}

// fb2k lib - get subitems

pfc::string8 ILOD_preview_leading::listGetSubItemText(ctx_t ctx, size_t item, size_t subItem) {
    const auto committed = ilo_get_committed_result();
    if (!m_ptag_result || !committed || item >= ilo_get_vtracks_desc().size()) {
        return "";
    }
    const size_t visible_tracks = ilo_get_vtracks_desc().size();
    if (subItem == kOriginalCol) {
        const auto row = discogger_preview::safe_value_index(
            item, m_ptag_result->old_value.get_count(), visible_tracks);
        return row == static_cast<size_t>(-1) ? pfc::string8("Review unavailable") :
            m_ptag_result->old_value[row].print();
    }
    if (subItem == kPlanCol) {
        if (m_draft_dirty) return "Apply edits to review";
        return normal_tag_row_plan(*committed, item, visible_tracks, CONF.awt_get_alt_mode());
    }

	if (subItem == 0) {

		return std::to_string(item + 1).c_str(); //# column
	}
	else if (subItem == 1) {

		return ilo_get_vtracks_desc().at(item);
	}
	else if (subItem == kDataCol) {

		pfc::array_t<string_encoded_array>* arr_sea_val = {};
		pfc::array_t<string_encoded_array>* cmp_old_sea_val = {};

		if (get_mode() == PreView::Normal) {
			arr_sea_val = &m_ptag_result->value;
		}
		else if (get_mode() == PreView::Diff) {
			arr_sea_val = &m_ptag_result->value;
			cmp_old_sea_val = &m_ptag_result->old_value;
		}
		else if (get_mode() == PreView::Original) {
			arr_sea_val = &m_ptag_result->old_value;
		}
		else {
			arr_sea_val = &m_ptag_result->value;
		}

		//need to split (no edits) or already multi
        const size_t visible = ilo_get_vtracks_desc().size();
        const size_t moditem = discogger_preview::safe_value_index(
            item, arr_sea_val->get_count(), visible);
        if (moditem == static_cast<size_t>(-1)) return "";

		pfc::string8 buffer;
		pfc::string8 cmp_old_buffer;

		buffer = (*arr_sea_val)[moditem].print();


		if (get_mode() == PreView::Diff) {

			if (cmp_old_sea_val) {
                const size_t moditem_cmp = discogger_preview::safe_value_index(
                    item, cmp_old_sea_val->get_count(), visible);
                if (moditem_cmp == static_cast<size_t>(-1)) return "";
				cmp_old_buffer = (*cmp_old_sea_val)[moditem_cmp].print();

				if (STR_EQUAL(buffer, cmp_old_buffer)) {
					buffer = "";
				}
				else if (!buffer.get_length()) {
					buffer = "<empty>";
				} 
			}
		}
		return buffer.c_str();
	}
	else {
		return "na";
	}
}
// fb2k lib - action

void ILOD_preview_leading::listItemAction(ctx_t ctx, size_t item) {

	listSubItemClicked(ctx, item, kDataCol);
}

// fb2k lib - subitem clicked

void ILOD_preview_leading::listSubItemClicked(ctx_t ctx, size_t item, size_t subItem) {

    if (item >= ilo_get_vtracks_desc().size() || !m_ptag_result ||
        !ilo_get_committed_result() || !m_ptag_result->tag_entry) return;
	if (listIsColumnEditable(ctx, subItem)) {

		if (!m_ptag_result->tag_entry->freeze_tag_name) {

			//edit
			ilo_get_uilist()->TableEdit_Start(item, kDataCol);
		}
	}
}

// get edit field

pfc::string8 ILOD_preview_leading::listGetEditField(ctx_t ctx, size_t item, size_t subItem, size_t& lineCount) {

	pfc::string8 out = listGetSubItemText(ctx, item, subItem);

	if (subItem == 2) {

		auto col_width = ilo_get_uilist()->GetColumnWidthF(subItem);

		CWindowDC dc(*ctx);
		SelectObjectScope fontScope(dc, ctx->GetFont());
	
		bool enable_multiline = enable_multiline_list_input(*ctx, ctx->GetFont(), col_width, out);

		lineCount = enable_multiline ? LINES_LONGFIELD : 1;
	}

	return out;
}

// set edit field

void ILOD_preview_leading::listSetEditField(ctx_t ctx, size_t item, size_t subItem, const char* val) {
    (void)ctx;
    if (!m_ptag_result || !val || subItem != kDataCol) return;
    const auto committed = ilo_get_committed_result();
    if (!committed || !m_ptag_result->tag_entry ||
        m_ptag_result->tag_entry->freeze_tag_name || get_mode() != PreView::Normal) return;
    const size_t visible_tracks = ilo_get_vtracks_desc().size();
    auto& values = m_ptag_result->value;
    const size_t current_index = discogger_preview::safe_value_index(
        item, values.get_count(), visible_tracks);
    if (current_index == static_cast<size_t>(-1)) return;

    string_encoded_array sea_val;
    const auto& initial = values[current_index];
    if (initial.has_array()) {
        std::vector<pfc::string8> parts;
        split(val, ";", 0, parts);
        for (auto part : parts)
            sea_val.append_item(part.trim(' '));
        sea_val.encode();
    } else {
        sea_val = val;
    }

    if (values.get_count() == 1 && visible_tracks > 1 &&
        !STR_EQUAL(sea_val.print(), values[0].print())) {
        // Clone the shared preview into per-track slots *before* assigning
        // the edited row. Do not destroy current values on allocation errors.
        pfc::array_t<string_encoded_array> expanded;
        for (size_t i = 0; i < visible_tracks; ++i)
            expanded.append_single(values[0]);
        values = std::move(expanded);
    }
    const size_t target = discogger_preview::safe_value_index(
        item, values.get_count(), visible_tracks);
    if (target != static_cast<size_t>(-1)) {
        values[target] = sea_val;
        m_draft_dirty = !tag_preview_values_equal(*committed, *m_ptag_result);
        if (ilo_get_uilist()) ilo_get_uilist()->UpdateItemsAll();
    }
}

// column editable

bool ILOD_preview_leading::listIsColumnEditable(ctx_t ctx, size_t subItem) {

	return (ilo_get_committed_result() && m_ptag_result && m_ptag_result->tag_entry &&
        !m_ptag_result->tag_entry->freeze_tag_name &&
        get_mode() == PreView::Normal && subItem == kDataCol);
}

// mode set/get

PreView ILOD_preview_leading::get_mode() {

	return m_viewmode;
}

//todo: mutex?

void ILOD_preview_leading::SetMode(PreView view_mode) {

	m_viewmode = view_mode;
}

#if defined(DISCOGGER_RUNNER_MEDIA_QA)
void ILOD_preview_leading::runner_qa_review_columns() {
    tag_mapping_entry entry;
    entry.tag_name = "TITLE";
    entry.enable_write = true;
    entry.enable_update = true;
    auto committed = std::make_shared<tag_result>();
    committed->tag_entry = &entry;
    committed->value.append_single(string_encoded_array(pfc::string8("New")));
    committed->old_value.append_single(string_encoded_array(pfc::string8("Old")));
    committed->old_value.append_single(string_encoded_array(pfc::string8("Keep")));
    committed->r_approved.append_single(true);
    committed->r_approved.append_single(false);
    committed->result_approved = true;
    auto draft = make_tag_value_draft(committed);
    class fixture : public ILOD_preview_leading {
    public:
        tag_result_ptr current, draft;
        std::vector<pfc::string8> descriptions{"First", "Second"};
        fixture(tag_result_ptr c, tag_result_ptr d)
            : ILOD_preview_leading(d, PreView::Normal), current(c), draft(d) {}
    private:
        PreView ilo_get_view_mode() override { return PreView::Normal; }
        tag_result_ptr ilo_get_item_result() override { return draft; }
        tag_result_ptr ilo_get_committed_result() override { return current; }
        CListControlOwnerData* ilo_get_uilist() override { return nullptr; }
        const std::vector<pfc::string8>& ilo_get_vtracks_desc() override { return descriptions; }
        const size_t ilo_get_finfo_count() override { return descriptions.size(); }
    } rows(committed, draft);
    ILOD_preview_leading& view = rows;
    const auto check = [](bool ok) {
        if (!ok) throw std::runtime_error("Native metadata review columns regression failed.");
    };
    check(view.listGetItemCount(nullptr) == 2);
    check(view.listGetSubItemText(nullptr, 0, kDataCol).equals("New"));
    check(view.listGetSubItemText(nullptr, 1, kOriginalCol).equals("Keep"));
    check(view.listGetSubItemText(nullptr, 0, kPlanCol).equals("Approved; replace"));
    check(view.listGetSubItemText(nullptr, 1, kPlanCol).equals("Keep original"));
    check(!view.listIsColumnEditable(nullptr, kOriginalCol) && !view.listIsColumnEditable(nullptr, kPlanCol));
    view.listSetEditField(nullptr, 0, kDataCol, "Draft");
    check(draft->value.get_count() == 2 && draft->value[0].print().equals("Draft"));
    check(committed->value.get_count() == 1 && committed->value[0].print().equals("New"));
    check(view.listGetSubItemText(nullptr, 0, kPlanCol).equals("Apply edits to review"));
    check(view.listGetSubItemText(nullptr, 1, kPlanCol).equals("Apply edits to review"));
    rows.current.reset();
    check(view.listGetItemCount(nullptr) == 0 && !view.listGetSubItemText(nullptr, 0, kPlanCol).get_length());
    view.listSetEditField(nullptr, 0, kDataCol, "Stale");
    check(draft->value[0].print().equals("Draft"));
    // Exercise the same approval helper used by the unmasked writer.
    check(normal_tag_row_approved(*committed, 0, false));
    check(!normal_tag_row_approved(*committed, 1, false));
    committed->r_usr_modded.resize(2); committed->r_usr_modded.set(0, false); committed->r_usr_modded.set(1, true);
    committed->r_usr_approved.resize(2); committed->r_usr_approved.set(0, false); committed->r_usr_approved.set(1, true);
    check(normal_tag_row_approved(*committed, 1, false));
    check(normal_tag_row_plan(*committed, 1, 2, false) == std::string("Approved; replace"));
    committed->r_usr_approved.set(1, false);
    check(!normal_tag_row_approved(*committed, 1, false));
    check(std::string(normal_tag_row_plan(*committed, 2, 2, false)) == "Review unavailable");
    committed->value[0] = "";
    check(std::string(normal_tag_row_plan(*committed, 0, 2, false)) == "Approved; remove");
    committed->value[0] = "Old";
    check(std::string(normal_tag_row_plan(*committed, 0, 2, false)) == "Approved; same display");
    committed->old_value[0] = "";
    check(std::string(normal_tag_row_plan(*committed, 0, 2, false)) == "Approved; add");
    committed->result_approved = false;
    entry.tag_name = TAG_RELEASE_ID;
    entry.enable_write = false;
    check(normal_tag_row_approved(*committed, 0, false));
    check(!normal_tag_row_approved(*committed, 0, true));
    check(!normal_tag_row_approved(*committed, 2, false));
    log_msg("DISCOGGER_NATIVE_REVIEW_II_F011_COLUMNS=PASS");
}
#endif
