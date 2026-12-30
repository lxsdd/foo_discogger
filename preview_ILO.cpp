#include "stdafx.h"

#include "utils.h"
#include "preview_list.h"
#include "preview_dialog.h"
#include "preview_ILO.h"
#include "discogger_result_alignment.h"
#include "discogger_async_write_lease.h"
#include <stdexcept>

void ILOD_preview::Enabled(bool enable) {
	auto* uilist = ilo_get_uilist();
	uilist->EnableWindow(enable);
}

void ILOD_preview::SetResults(const std::weak_ptr<void>& ptag_writer, PreView preview_mode, std::vector<preview_stats> m_vstats) {

	m_tag_writer = std::static_pointer_cast<TagWriter>(ptag_writer.lock());
	m_preview_mode = preview_mode;
	m_v_stats = m_vstats;

	auto* uilist = ilo_get_uilist();
	ListView_SetItemCountEx(uilist->m_hWnd, listGetItemCount(nullptr), 0);
	uilist->Invalidate();
}

//IListControlOwnerDataSource overrides

size_t ILOD_preview::listGetItemCount(ctx_t ctx) {

	if (m_tag_writer && !m_tag_writer->ResultsReady()) {

		return 0;
	}

	if (m_tag_writer) {
		return m_tag_writer->tag_results.get_count();
	}
	return 0;
}


// Owner-data callbacks may still arrive for the previous list size during
// regeneration. Validate the current result before indexing any value.
tag_result_ptr ILOD_preview::current_result(size_t item) const {
    if (!m_tag_writer || !m_tag_writer->ResultsReady() ||
        item >= m_tag_writer->tag_results.get_count()) return {};
    const auto result = m_tag_writer->tag_results[item];
    if (!result || !result->tag_entry ||
        !discogger_result_alignment::valid_result_shape(
            result->r_approved.get_count(), result->r_approved.get_count(),
            result->value.get_count(), result->old_value.get_count())) return {};
    return result;
}

// print debug

pfc::string8 print_stenar(const pfc::array_t<string_encoded_array>&input) {
	pfc::string8 result = "";
	if (input.get_size() == 1) {
		result = input[0].print_raw();
	}
	else {
		result << "(multiple values) ";
		const auto count = input.get_count();
		size_t done = 0;
		for (unsigned int i = 0; i < count; i++) {
			auto part = input[i].print_raw();
			if (part.get_length()) {
				if (done) {
					result << "; ";
				}
				result << part;
				done++;
			}
		}
		if (!done) {
			result = "";
		}
	}
	return result;
}

// print normal (original: input oldvalue, results: input value)

pfc::string8 print_normal(const pfc::array_t<string_encoded_array>&input) {
	pfc::string8 result = "";
	if (!input.size()) {
		//todo: identify crash scenario for null result
		return "#error";
	}
	if (input.get_size() == 1) {
		result = input[0].print();
	}
	else {
		bool allequal = true;
		pfc::string8 commonval = input[0].print();
		for (auto w : input) {
			if (!(allequal = (STR_EQUAL(w.print(), commonval)))) {
				break;
			}
		}

		if (allequal) {
			result = commonval;
		}
		else {
			pfc::array_t<pfc::string8> parts;
			const auto count = input.get_count();
			for (unsigned int i = 0; i < count; i++) {
				auto part = input[i].print();
				if (part.get_length()) {
					bool duplicate = false;
					for (size_t j = 0; j < parts.get_size(); j++) {
						if (STR_EQUAL(parts[j], part)) {
							duplicate = true;
							break;
						}
					}
					if (!duplicate) {
						parts.append_single(part);
					}
				}
			}
			if (parts.get_size() && !allequal) {
				result << "(multiple values) " << join(parts, "; ");
			}
		}
	}
	return result;
}

// print difference

pfc::string8 print_difference(const pfc::array_t<string_encoded_array>&input, const pfc::array_t<string_encoded_array>&old_input) {
	const size_t count = input.get_count();
	const size_t old_count = old_input.get_count();
	const size_t max_count = max(count, old_count);
    if (!count || !old_count ||
        (count != 1 && old_count != 1 && count != old_count))
        return "Review unavailable";

	//todo: check no change vs change to blank

	pfc::string8 result = "";
	if (max_count == 1) {
		if (!STR_EQUAL(old_input[0].print(), pfc::lineEndingsToWin(input[0].print()))) {
			if (!input[0].print().get_length())
				result << "(changed) ";
			result << input[0].print();
		}
	}
	else {
		size_t changes = 0;
		pfc::array_t<pfc::string8> parts;
		for (unsigned int i = 0; i < max_count; i++) {
			size_t ii = count == 1 ? 0 : i;
			size_t oi = old_count == 1 ? 0 : i;
			if (!STR_EQUAL(input[ii].print(), old_input[oi].print())) {
				changes++;
				auto part = input[ii].print();
				if (part.get_length()) {
					bool duplicate = false;
					for (size_t j = 0; j < parts.get_size(); j++) {
						if (STR_EQUAL(parts[j], part)) {
							duplicate = true;
							break;
						}
					}
					if (!duplicate) {
						parts.append_single(part);
					}
				}
			}
		}
		if (parts.get_size()) {
			result << "(" << changes << " changed) " << join(parts, "; ");
		}
		else {
			if (changes) {
				if (!input[0].print().get_length())
					result << "(changed)";
			}
		}
	}
	return result;
}


static pfc::array_t<string_encoded_array>GetPreviewValue(const tag_result_ptr & result) {
	pfc::array_t<string_encoded_array> value;
	if (!result->result_approved && result->changed)
		return result->old_value;
	else
		return result->value;
}

// print result with mode param

pfc::string8 print_result_in_mode(const tag_result_ptr & result, PreView preview_mode) {

	pfc::string8 mode_result;

	if (preview_mode == PreView::Normal) {
		mode_result = print_normal(GetPreviewValue(result));
	}
	else if (preview_mode == PreView::Diff) {
		mode_result = print_difference(result->value, result->old_value);
	}
	else if (preview_mode == PreView::Original) {
		mode_result = print_normal(result->old_value);
	}
	else {
		mode_result = print_stenar(result->value);
	}
	return mode_result;
}

//public (> preview dialog context menu)
pfc::string8 ILOD_preview::GetListRow(size_t row, PreView mode) {
    const auto result = current_result(row);
    return result ? print_result_in_mode(result, mode) : pfc::string8();
}

// fb2k lib - get subitems

pfc::string8 ILOD_preview::listGetSubItemText(ctx_t ctx, size_t item, size_t subItem) {
    const auto result = current_result(item);
    if (!result) return "";
    if (subItem == 0) return result->tag_entry->tag_name;
    if (subItem == 1) return print_result_in_mode(result, m_preview_mode);
    if (item >= m_v_stats.size()) return subItem >= 2 && subItem <= 5 ? "n/a" : "";
    const auto& stats = m_v_stats[item];
    switch (subItem) {
    case 2: return std::to_string(stats.m_totalwrites).c_str();
    case 3: return std::to_string(stats.m_totalupdates).c_str();
    case 4: return std::to_string(stats.totalskips).c_str();
    case 5: return std::to_string(stats.totalequal).c_str();
    default: return "";
    }
}
// fb2k lib - action, edit, clicked - not implemented

void ILOD_preview::listSelChanged(ctx_t) {
	auto* uilist = ilo_get_uilist();
	if (uilist->TableEdit_IsActive()) {
		uilist->TableEdit_Abort(true);
		const auto selected = uilist->GetSingleSel();
        if (current_result(selected)) uilist->UpdateItem(selected);
	}
}

void ILOD_preview::listItemAction(ctx_t, size_t) {
	auto* uilist = ilo_get_uilist();
	if (auto* list = dynamic_cast<CPreviewList*>(uilist)) list->Default_Action();
}

bool ILOD_preview::listEditCanAdvanceHere(ctx_t, size_t item, size_t subItem, uint32_t whatHappened) {

	return subItem == 1 && is_result_editable(item);

}

uint32_t ILOD_preview::listGetEditFlags(ctx_t ctx, size_t item, size_t subItem) {
	return subItem == 1 && is_result_editable(item) ? 0 : InPlaceEdit::KFlagReadOnly;
}

pfc::string8 ILOD_preview::listGetEditField(ctx_t ctx, size_t item, size_t subItem, size_t & lineCount) {
    lineCount = 1;
    const auto result = current_result(item);
    if (!result) return "";
    pfc::string8 out = listGetSubItemText(ctx, item, subItem);
    if (subItem == 1 && ctx && is_result_editable(item)) {
        auto col_width = ilo_get_uilist()->GetColumnWidthF(subItem);
        CWindowDC dc(*ctx);
        SelectObjectScope fontScope(dc, ctx->GetFont());
        lineCount = enable_multiline_list_input(*ctx, ctx->GetFont(), col_width, out) ? LINES_LONGFIELD : 1;
    }
    return out;
}

void ILOD_preview::listSetEditField(ctx_t ctx, size_t item, size_t subItem, const char* val) {
    if (subItem != 1 || !val || !is_result_editable(item)) {
        auto* uilist = ilo_get_uilist();
        if (uilist && uilist->TableEdit_IsActive()) uilist->TableEdit_Abort(false);
        return;
    }
    const auto result = current_result(item);
    if (!result) return;
    string_encoded_array sea_val;
    if (result->value[0].has_array()) {
        std::vector<pfc::string8> vsplit;
        split(val, ";", 0, vsplit);
        for (auto w : vsplit) sea_val.append_item(w.trim(' '));
        sea_val.encode();
    } else {
        sea_val = val;
    }
    // A prepared edit may span UI callbacks. Never modify a generation
    // currently owned by the physical writer or a replaced row.
    if (!is_result_editable(item) || current_result(item) != result) return;
    // Preserve aggregate editing: one common proposed value for the tag.
    result->value.force_reset();
    result->value.append_single(sea_val);
    pfc::bit_array_bittable tag_mask(bit_array_false(), m_tag_writer->tag_results.get_count());
    tag_mask.set(item, true);
    ((CPreviewTagsDialog*)this)->cb_refresh_ui_tag_results(tag_mask);
}

bool ILOD_preview::listIsColumnEditable(ctx_t, size_t subItem) {
	auto* uilist = ilo_get_uilist();
	size_t item = uilist->GetFocusItem();
	return subItem == 1 && is_result_editable(item);
}

void ILOD_preview::listSubItemClicked(ctx_t ctx, size_t item, size_t subItem) {
    if (subItem == 1 && is_result_editable(item) && listIsColumnEditable(ctx, subItem)) {
        auto* uilist = ilo_get_uilist();
        uilist->TableEdit_Start(item, 1);
    }
}
bool ILOD_preview::is_result_editable(size_t item) {
    if (!g_discogs || g_discogs->locked_tag_generation ||
        discogger_write_safety::physical_write_gate().busy()) return false;
    const auto result = current_result(item);
    return result && m_preview_mode == PreView::Normal && g_discogs &&
        !g_discogs->preview_modal_tag_dialog && !result->tag_entry->freeze_tag_name;
}

bool ILOD_preview::listIsSubItemGrayed(ctx_t, size_t item, size_t subItem) {
	const auto result = current_result(item);
    return !result || result->tag_entry->freeze_tag_name;
}

#if defined(DISCOGGER_RUNNER_MEDIA_QA)
void ILOD_preview::runner_qa_stale_rows() {
    class fixture : public ILOD_preview {
        CListControlOwnerData* ilo_get_uilist() override { return nullptr; }
    } rows;
    ILOD_preview& view = rows;
    const auto check = [](bool ok) {
        if (!ok) throw std::runtime_error("Native aggregate preview stale row regression failed.");
    };
    for (size_t item : {size_t(0), size_t(7), static_cast<size_t>(-1)}) {
        check(!view.is_result_editable(item));
        check(view.listIsSubItemGrayed(nullptr, item, 1));
        check(view.listGetEditFlags(nullptr, item, 1) == InPlaceEdit::KFlagReadOnly);
        check(!view.GetListRow(item, PreView::Normal).get_length());
        check(!view.listGetSubItemText(nullptr, item, 2).get_length());
        size_t lines = 9;
        check(!view.listGetEditField(nullptr, item, 1, lines).get_length() && lines == 1);
        view.listSetEditField(nullptr, item, 1, "stale");
        view.listSubItemClicked(nullptr, item, 1);
    }
    view.m_tag_writer = std::make_shared<TagWriter>(file_info_manager_ptr{}, Release_ptr{});
    auto stale = std::make_shared<tag_result>();
    stale->tag_entry = nullptr;
    stale->value.append_single(string_encoded_array(pfc::string8("Unchanged")));
    view.m_tag_writer->tag_results.append_single(stale);
    check(view.listGetItemCount(nullptr) == 0);
    check(!view.is_result_editable(0) && !view.is_result_editable(1));
    view.listSetEditField(nullptr, 0, 1, "stale");
    check(stale->value[0].print().equals("Unchanged"));
    // Exercise the ready-list boundary as well: a valid row, a missing
    // entry, a null result, an incomplete result, and a shortened list.
    tag_mapping_entry entry;
    entry.tag_name = "TITLE";
    entry.freeze_tag_name = false;
    auto valid = std::make_shared<tag_result>();
    valid->tag_entry = &entry;
    valid->value.append_single(string_encoded_array(pfc::string8("Proposed")));
    valid->old_value.append_single(string_encoded_array(pfc::string8("Original")));
    valid->r_approved.append_single(true);
    valid->result_approved = true;
    auto incomplete = std::make_shared<tag_result>();
    incomplete->tag_entry = &entry;
    incomplete->value.append_single(string_encoded_array(pfc::string8("Incomplete")));
    view.m_tag_writer->tag_results.append_single(valid);
    view.m_tag_writer->tag_results.append_single(tag_result_ptr{});
    view.m_tag_writer->tag_results.append_single(incomplete);
    view.m_tag_writer->atm_tag_results_ready = true;
    view.m_preview_mode = PreView::Normal;
    check(view.listGetItemCount(nullptr) == 4);
    check(view.GetListRow(1, PreView::Normal).equals("Proposed"));
    check(view.listGetSubItemText(nullptr, 1, 0).equals("TITLE"));
    check(view.listGetSubItemText(nullptr, 1, 2).equals("n/a"));
    check(!view.listIsSubItemGrayed(nullptr, 1, 1));
    check(view.listGetEditFlags(nullptr, 1, 0) == InPlaceEdit::KFlagReadOnly);
    for (size_t item : {size_t(0), size_t(2), size_t(3), size_t(4), static_cast<size_t>(-1)}) {
        check(!view.is_result_editable(item));
        check(view.listIsSubItemGrayed(nullptr, item, 1));
        check(!view.listGetSubItemText(nullptr, item, 0).get_length());
        view.listSetEditField(nullptr, item, 1, "stale");
    }
    view.listSetEditField(nullptr, 1, 0, "wrong column");
    view.listSetEditField(nullptr, 1, 1, nullptr);
    entry.freeze_tag_name = true;
    check(!view.is_result_editable(1) && view.listIsSubItemGrayed(nullptr, 1, 1));
    view.listSetEditField(nullptr, 1, 1, "frozen");
    check(valid->value[0].print().equals("Proposed"));
    view.m_tag_writer->tag_results.force_reset();
    check(!view.is_result_editable(1) && !view.GetListRow(1, PreView::Normal).get_length());
    pfc::array_t<string_encoded_array> empty, one, two, three;
    one.append_single(string_encoded_array(pfc::string8("a")));
    two.append_single(string_encoded_array(pfc::string8("b")));
    two.append_single(string_encoded_array(pfc::string8("b")));
    three = two;
    three.append_single(string_encoded_array(pfc::string8("c")));
    check(print_difference(empty, one).equals("Review unavailable"));
    check(print_difference(one, empty).equals("Review unavailable"));
    check(print_difference(two, three).equals("Review unavailable"));
    check(print_difference(one, two).get_length() != 0);
    check(!print_difference(one, one).get_length());
}
#endif
