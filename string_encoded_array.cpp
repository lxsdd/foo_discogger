#include "stdafx.h"
#include "string_encoded_array.h"
#include "utils.h"
#include <limits>
#include <algorithm>
#include <string_view>

inline void PRINTDOUBLE(pfc::string8 &v, double d) {
    if (!std::isfinite(d)) {
        string_encoding_exception ex;
        ex << "Non-finite arithmetic result.";
        throw ex;
    }
    std::ostringstream s;
    s << d;
    v = pfc::string8(s.str().c_str());
}

string_encoded_array::string_encoded_array() {
}

string_encoded_array::string_encoded_array(const char c) {
	set_value(c);
}

string_encoded_array::string_encoded_array(const pfc::string8 &str) {
	set_value(str);
}

string_encoded_array::string_encoded_array(const pfc::array_t<pfc::string8> &arr) {
	set_value(arr);
}

void string_encoded_array::set_value(const pfc::string8 &str) {
	set_value((const char*)str);
}

// Bound recursion for untrusted encoded metadata; valid Discogs arrays are shallow.
static constexpr size_t encoded_array_depth_limit = 64;
// Local limits on explicit formatter-driven expansion, not metadata decoding.
static constexpr size_t formatter_expansion_byte_limit = 1024 * 1024;
static constexpr size_t formatter_expansion_width_limit = 65536;

void string_encoded_array::set_value(const char c) {
    pfc::string8 decoded;
    decoded.add_char(c);
    value = decoded;
    sub_array.force_reset();
    m_depth = 0;
    dirty = false;
}

void string_encoded_array::set_value(const char *str) {
    const auto reject = [](const char* reason) {
        string_encoding_exception ex;
        ex << reason;
        throw ex;
    };
    if (!str) reject("Null encoded array input.");
    // Copy before touching current state: input may refer to this value or
    // to a child of this array. Decode all children privately before commit.
    const pfc::string8 decoded(str);
    const char* input = decoded.get_ptr();
    const size_t length = decoded.get_length();
    pfc::array_t<string_encoded_array> parsed;
    size_t max_depth = 0;
    if (length >= 2 && input[0] == LIST_START && input[length - 1] == LIST_END) {
        pfc::string8 item;
        size_t depth = 1;
        max_depth = 1;
        for (size_t pos = 1; pos < length - 1; ++pos) {
            if (input[pos] == LIST_START) {
                if (depth == encoded_array_depth_limit) reject("Encoded array nesting limit exceeded.");
                ++depth;
                max_depth = (std::max)(max_depth, depth);
            } else if (input[pos] == LIST_END) {
                if (depth == 1) reject("Corrupt encoded array: premature end.");
                --depth;
            } else if (input[pos] == LIST_SEP && depth == 1) {
                parsed.append_single(string_encoded_array(item));
                item.reset();
                continue;
            }
            item.add_byte(input[pos]);
        }
        if (depth != 1) reject("Corrupt encoded array: unclosed nested list.");
        // Preserve the historical empty encoding as one empty scalar child.
        parsed.append_single(string_encoded_array(item));
    } else {
        for (size_t i = 0; i < length; ++i)
            if (input[i] == LIST_START || input[i] == LIST_END || input[i] == LIST_SEP)
                reject("Corrupted array string: missing start byte");
    }
    value = decoded;
    sub_array.move_from(parsed);
    m_depth = max_depth;
    dirty = false;
}

void string_encoded_array::set_value(const pfc::array_t<pfc::string8> &arr) {
    const size_t count = arr.get_size();
    pfc::array_t<string_encoded_array> parsed;
    parsed.set_size(count);
    size_t max_depth = 0;
    for (size_t i = 0; i < count; ++i) {
        string_encoded_array add(arr[i]);
        if (add.get_depth() >= encoded_array_depth_limit) {
            string_encoding_exception ex;
            ex << "Encoded array nesting limit exceeded.";
            throw ex;
        }
        parsed[i] = add;
        max_depth = (std::max)(max_depth, add.get_depth());
    }
    sub_array.move_from(parsed);
    m_depth = max_depth + 1;
    dirty = true;
}

void string_encoded_array::append_item_checked(const string_encoded_array& v, bool infer_empty) {
    if (v.m_depth >= encoded_array_depth_limit) {
        string_encoding_exception ex;
        ex << "Invalid append item depth.";
        throw ex;
    }
    const size_t required = v.m_depth + 1;
    const bool scalar = m_depth == 0;
    const bool infer = m_depth == ~size_t(0) || (infer_empty && m_depth == 1 && !get_width());
    const size_t target = scalar ? 1 : (infer ? required : m_depth);
    if (target != required) {
        string_encoding_exception ex;
        ex << "Append array item of depth " << v.m_depth << ", required " << target - 1;
        throw ex;
    }
    if (scalar) {
        pfc::array_t<string_encoded_array> staged;
        staged.append_single(string_encoded_array(value));
        staged.append_single(v);
        sub_array.move_from(staged);
    } else {
        sub_array.append_single(v);
    }
    m_depth = target;
    dirty = true;
}

void string_encoded_array::append_item(const string_encoded_array &v) {
    // The reference may identify a child of this array or the array itself.
    const string_encoded_array stable(v);
    append_item_checked(stable, false);
}

void string_encoded_array::append_item_val(const string_encoded_array v) {
    append_item_checked(v, true);
}

void string_encoded_array::set_item(size_t i, string_encoded_array &v) {
    if (!has_array() || i >= get_width() || v.m_depth >= encoded_array_depth_limit ||
            v.m_depth + 1 != m_depth) {
        string_encoding_exception ex;
        ex << "Invalid array item replacement.";
        throw ex;
    }
    const string_encoded_array stable(v);
    sub_array[i] = stable;
    dirty = true;
}

void string_encoded_array::encode() {
    if (!dirty) return;
    if (has_array()) {
        pfc::string8 encoded;
        encoded.add_byte(LIST_START);
        const size_t count = sub_array.get_size();
        for (size_t i = 0; i < count; ++i) {
            sub_array[i].encode();
            encoded.add_string(sub_array[i].get_cvalue());
            if (i != count - 1) encoded.add_byte(LIST_SEP);
        }
        encoded.add_byte(LIST_END);
        value = encoded;
    }
    dirty = false;
}

bool string_encoded_array::limit_depth(size_t depth) {
	if (m_depth > depth) {
		bool changed = false;
		if (depth == 0) {
			join();
			sub_array.force_reset();
			dirty = false;
			changed = true;
		}
		else {
			for (size_t i = 0; i < sub_array.get_size(); i++) {
				bool _changed = sub_array[i].limit_depth(depth - 1);
				changed |= _changed;
			}
			if (changed) {
				dirty = true;
			}
		}
		m_depth = depth;
		return changed;
	}
	return false;
}

bool string_encoded_array::expand_depth(size_t depth) {
    if (!depth) return false;
    if (depth > encoded_array_depth_limit || (has_array() && m_depth > depth)) {
        string_encoding_exception ex;
        ex << "Invalid field expansion depth.";
        throw ex;
    }
    // Field expansion preserves scalar contents and pads absent branches.
    // Work on a private copy so a failed allocation/validation cannot leave
    // a partly expanded field or incorrect depth in the caller's value.
    string_encoded_array staged(*this);
    const auto expand = [&](const auto& self, string_encoded_array& node, size_t target) -> bool {
        if (!target) {
            if (node.has_array()) {
                string_encoding_exception ex;
                ex << "Field expansion cannot reduce array depth.";
                throw ex;
            }
            return false;
        }
        bool changed = node.m_depth != target;
        if (!node.has_array() || !node.get_width()) {
            const pfc::string8 seed = node.has_array() ? pfc::string8("") : node.value;
            node.sub_array.force_reset();
            node.sub_array.append_single(string_encoded_array(seed));
            changed = true;
        }
        for (size_t i = 0; i < node.get_width(); ++i) {
            changed |= self(self, node.sub_array[i], target - 1);
            changed |= node.sub_array[i].dirty && !node.dirty;
        }
        node.m_depth = target;
        node.dirty |= changed;
        return changed;
    };
    if (!expand(expand, staged, depth)) return false;
    *this = staged;
    return true;
}

void string_encoded_array::split(const pfc::string8 &delim) {
    if (has_array() || !delim.get_length()) {
        string_encoding_exception ex;
        ex << "Split requires a scalar and a nonempty delimiter.";
        throw ex;
    }
    const std::string_view input(value.get_ptr(), value.get_length());
    const std::string_view separator(delim.get_ptr(), delim.get_length());
    if (input.find_first_of("\x01\x02\x03") != std::string_view::npos) {
        string_encoding_exception ex;
        ex << "Split input contains encoded array delimiters.";
        throw ex;
    }
    pfc::array_t<pfc::string8> tokens;
    size_t start = 0;
    while (start < input.size()) {
        const size_t end = input.find(separator, start);
        if (end == std::string_view::npos) {
            tokens.append_single(pfc::string8(input.data() + start, input.size() - start));
            break;
        }
        tokens.append_single(pfc::string8(input.data() + start, end - start));
        start = end + separator.size();
    }
    // Match historical leading/interior blank handling and omit a trailing blank.
    // Publish the whole array even when there is exactly one token or none.
    set_value(tokens);
}

void string_encoded_array::increase_width(size_t length) {
    // arrayn() repeats its first item. Stage privately before replacing the
    // old children, including an explicit zero-width result.
    if (!has_array() || (length != 0 && !get_width()) ||
        length > formatter_expansion_width_limit) {
        string_encoding_exception ex;
        ex << "Invalid or excessive array repetition width.";
        throw ex;
    }
    pfc::array_t<string_encoded_array> repeated;
    size_t result_depth = 1;
    if (length != 0) {
        string_encoded_array first = sub_array[0];
        const size_t bytes = first.get_cvalue().get_length();
        // Two delimiters plus separators; division avoids multiplication overflow.
        if (first.m_depth >= encoded_array_depth_limit ||
            bytes >= formatter_expansion_byte_limit ||
            length > (formatter_expansion_byte_limit - 1) / (bytes + 1)) {
            string_encoding_exception ex;
            ex << "Array repetition exceeds formatter output limit.";
            throw ex;
        }
        result_depth = first.m_depth + 1;
        repeated.set_size(length);
        for (size_t i = 0; i < length; ++i) repeated[i] = first;
    }
    sub_array.move_from(repeated);
    m_depth = result_depth;
    dirty = true;
}

bool string_encoded_array::branch_execute(bool(string_encoded_array::*func)(), size_t depth) {
	if (m_depth > depth) {
		const size_t count = get_width();
		bool _changed = false;
		size_t result_depth = 1;
		try {
			for (size_t i = 0; i < count; i++) {
				bool changed = sub_array[i].branch_execute(func, depth);
				// Retain earlier unencoded changes even if the current operation is a no-op.
				dirty |= sub_array[i].dirty || changed;
				// The array depth is the maximum over every child, not the last changed child.
				result_depth = (std::max)(result_depth, sub_array[i].m_depth + 1);
				_changed |= changed;
			}
		} catch (...) {
			recover_branch_state();
			throw;
		}
		if (_changed) m_depth = result_depth;
		dirty |= _changed;
		return _changed;
	}
	else if (m_depth == depth) {
		bool _dirty = false;
		if (has_array() || value.get_length()) {
			_dirty = (this->*func)();
		}
		if (!has_array()) {
			dirty = false;
		}
		else {
			dirty |= _dirty;
		}
		return _dirty;
	}
	else {
		return false;
	}
}

bool string_encoded_array::branch_execute(bool(string_encoded_array::*func)(const string_encoded_array&), const string_encoded_array &other1, size_t depth, size_t other_depth) {
	const bool array1 = other1.has_array();
	if (m_depth > depth) {
		const size_t count = get_width();
		if (other_depth > other1.m_depth) {
			array_param_too_shallow(2, other1.m_depth, other_depth);
		}
		if (array1 && other1.m_depth > other_depth && other1.get_width() != count) {
			array_param_wrong_width(2, other1.m_depth, other1.get_width(), count);
		}
		const string_encoded_array *p1 = &other1;
		bool _changed = false;
		size_t result_depth = 1;
		try {
			for (size_t i = 0; i < count; i++) {
				if (array1 && other1.m_depth > other_depth) {
					p1 = &other1.get_citem(i);
				}
				bool changed = sub_array[i].branch_execute(func, *p1, depth, other_depth);
				// Retain earlier unencoded changes even if the current operation is a no-op.
				dirty |= sub_array[i].dirty || changed;
				// The array depth is the maximum over every child, not the last changed child.
				result_depth = (std::max)(result_depth, sub_array[i].m_depth + 1);
				_changed |= changed;
			}
		} catch (...) {
			recover_branch_state();
			throw;
		}
		if (_changed) m_depth = result_depth;
		dirty |= _changed;
		return _changed;
	}
	else if (m_depth == depth) {
		bool _dirty = false;
		if (has_array() || value.get_length() || other1.has_array() || other1.value.get_length()) {
			_dirty = (this->*func)(other1);
		}
		if (!has_array()) {
			dirty = false;
		}
		else {
			dirty |= _dirty;
		}
		return _dirty;
	}
	else {
		return false;
	}
}

bool string_encoded_array::branch_execute(bool(string_encoded_array::*func)(const string_encoded_array&, const string_encoded_array&), const string_encoded_array &other1, const string_encoded_array &other2, size_t depth, size_t other_depth) {
	const bool array1 = other1.has_array();
	const bool array2 = other2.has_array();
	if (m_depth > depth) {
		const size_t count = get_width();

		if (other_depth > other1.m_depth) {
			array_param_too_shallow(2, other1.m_depth, other_depth);
		}
		if (other_depth > other2.m_depth) {
			array_param_too_shallow(3, other2.m_depth, other_depth);
		}
		if (array1 && other1.m_depth > other_depth && other1.get_width() != count) {
			array_param_wrong_width(2, other1.m_depth, other1.get_width(), count);
		}
		else if (array2 && other2.m_depth > other_depth && other2.get_width() != count) {
			array_param_wrong_width(3, other2.m_depth, other2.get_width(), count);
		}
		const string_encoded_array *p1 = &other1;
		const string_encoded_array *p2 = &other2;
		bool _changed = false;
		size_t result_depth = 1;
		try {
			for (size_t i = 0; i < count; i++) {
				if (array1 && other1.m_depth > other_depth) {
					p1 = &other1.get_citem(i);
				}
				if (array2 && other2.m_depth > other_depth) {
					p2 = &other2.get_citem(i);
				}
				bool changed = sub_array[i].branch_execute(func, *p1, *p2, depth);
				// Retain earlier unencoded changes even if the current operation is a no-op.
				dirty |= sub_array[i].dirty || changed;
				// The array depth is the maximum over every child, not the last changed child.
				result_depth = (std::max)(result_depth, sub_array[i].m_depth + 1);
				_changed |= changed;
			}
		} catch (...) {
			recover_branch_state();
			throw;
		}
		if (_changed) m_depth = result_depth;
		dirty |= _changed;
		return _changed;
	}
	else if (m_depth == depth) {
		bool changed = false;
		if (has_array() || value.get_length() || other1.has_array() || other1.value.get_length() || other2.has_array() || other2.value.get_length()) {
			changed = (this->*func)(other1, other2);
		}
		if (!has_array()) {
			dirty = false;
		}
		else {
			dirty |= changed;
		}
		return changed;
	}
	else {
		return false;
	}
}

// A failed child can already have committed changes to earlier descendants.
// Recover only the local representation; never swallow the original error.
void string_encoded_array::recover_branch_state() {
    size_t result_depth = 1;
    const size_t count = get_width();
    for (size_t i = 0; i < count; ++i) {
        const auto& child = sub_array[i];
        dirty |= child.dirty;
        result_depth = (std::max)(result_depth, child.m_depth + 1);
    }
    dirty |= m_depth != result_depth;
    m_depth = result_depth;
}

void string_encoded_array::unique() {
	if (has_array()) {
		encode();
		size_t i = 1;
		size_t count = get_width();
		while (i < count) {
			bool duplicate = false;
			for (size_t j = 0; j < i; j++) {
				if (STR_EQUAL(sub_array[j].value, sub_array[i].value)) {
					duplicate = true;
					break;
				}
			}
			if (duplicate) {
				for (size_t j = i + 1; j < sub_array.get_size(); j++) {
					sub_array[j - 1] = sub_array[j];
				}
				sub_array.set_size(sub_array.get_size() - 1);
				count--;
				dirty = true;
				continue;
			}
			i++;
		}
	}
}

void string_encoded_array::flatten() {
    if (!has_array()) return;
    bool changed = m_depth != 1;
    const size_t count = get_width();
    for (size_t i = 0; i < count; ++i) {
        changed |= sub_array[i].has_array();
        dirty |= sub_array[i].dirty;
    }
    if (!changed) return;
    // Collect leaves in their original order without mutating intermediate
    // child arrays. Publish the flattened shape and depth together.
    pfc::array_t<string_encoded_array> leaves;
    const auto collect = [&](const auto& self, const string_encoded_array& node) -> void {
        if (node.has_array()) {
            for (size_t i = 0; i < node.get_width(); ++i)
                self(self, node.sub_array[i]);
        } else {
            leaves.append_single(node);
        }
    };
    collect(collect, *this);
    sub_array.move_from(leaves);
    m_depth = 1;
    dirty = true;
}

void string_encoded_array::force_array(size_t depth) {
    if (!depth || depth > encoded_array_depth_limit) {
        string_encoding_exception ex;
        ex << "Invalid forced array depth.";
        throw ex;
    }
    if (m_depth == 0) {
        expand_depth(depth);
    } else if (m_depth == ~size_t(0)) {
        m_depth = depth;
        dirty = true;
    }
}

bool string_encoded_array::_join(const string_encoded_array &delim) {
	PFC_ASSERT(m_depth == 1);
	if (delim.has_array() && delim.m_depth != m_depth) {
		array_param_too_deep(2);
	}
	pfc::string8 joined;
	bool first = true;
	const string_encoded_array *pd = &delim;
	const size_t count = sub_array.get_size();
	for (size_t i = 0; i < count; i++) {
		const pfc::string8& sub_item = sub_array[i].value;
		if (!sub_item.get_length()) {  // filter out empty strings when force squashing array
			continue;
		}
		if (!first) {
			if (delim.has_array()) {
				const size_t width = delim.get_width();
				if (!width) {
					string_encoding_exception ex;
					ex << "Empty delimiter array.";
					throw ex;
				}
				// Use the original item position; skipped blanks also skip their delimiter.
				pd = &delim.get_citem((i - 1) % width);
			}
			joined.add_string(pd->value);
		}
		first = false;
		joined.add_string(sub_item);
	}
	value = joined;
	sub_array.force_reset();
	m_depth = 0;
	return true;
}

bool string_encoded_array::_joinnames(const string_encoded_array &delim) {
	PFC_ASSERT(m_depth == 1);
	if (delim.has_array() && delim.m_depth != m_depth) {
		array_param_too_deep(2);
	}
	pfc::string8 joined;
	bool first = true;
	const string_encoded_array *pd = &delim;
	const size_t count = sub_array.get_size();
	for (size_t i = 0; i < count; i++) {
		const pfc::string8& sub_item = sub_array[i].value;
		if (!sub_item.get_length()) {  // filter out empty strings when force squashing array
			continue;
		}
		if (!first) {
			if (delim.has_array()) {
				const size_t width = delim.get_width();
				if (!width) {
					string_encoding_exception ex;
					ex << "Empty delimiter array.";
					throw ex;
				}
				pd = &delim.get_citem((i - 1) % width);
			}
			if (!STR_EQUAL(pd->value, ",")) {
				joined.add_char(' ');
			}
			joined.add_string(pd->value);
			joined.add_char(' ');
		}
		first = false;
		joined.add_string(sub_item);
	}
	value = joined;
	sub_array.force_reset();
	m_depth = 0;
	return true;
}

bool string_encoded_array::_zip(const string_encoded_array &other) {
	PFC_ASSERT(m_depth == 0);
	if (other.m_depth != m_depth) {
		array_param_too_deep(2);
	}
	// don't zip when left side is empty string.
	if (value.get_length() && other.value.get_length()) {
		value << other.value;
		return true;
	}
	return false;
}

bool string_encoded_array::_zip2(const string_encoded_array &other) {
	PFC_ASSERT(m_depth == 0);
	if (other.m_depth != m_depth) {
		array_param_too_deep(2);
	}
	value << other.value;
	return true;
}

bool string_encoded_array::_replace(const string_encoded_array &find, const string_encoded_array &with) {
	PFC_ASSERT(m_depth == 0);
	if (find.m_depth != m_depth) {
		array_param_too_deep(2);
	}
	else if (with.m_depth != m_depth) {
		array_param_too_deep(3);
	}
	return value.replace_string(find.value, with.value) != 0;
}

bool string_encoded_array::_replace_exp(const string_encoded_array& find, const string_encoded_array& with) {
    PFC_ASSERT(m_depth == 0);
    if (find.m_depth != m_depth) {
        array_param_too_deep(2);
    }
    else if (with.m_depth != m_depth) {
        array_param_too_deep(3);
    }

    try {
        const std::regex expression(find.print().c_str());
        const std::string original(value.toString());
        const std::string replaced = std::regex_replace(original, expression, with.value.c_str());
        if (replaced == original) return false;
        value.set_string(replaced.c_str());
        return true;
    }
    catch (const std::regex_error& e) {
        // Error text is an actual scalar mutation, not a no-op.
        value.set_string(e.what());
        return true;
    }
}

bool string_encoded_array::_search_exp(const string_encoded_array& find) {
    PFC_ASSERT(m_depth == 0);
    if (find.m_depth != m_depth) {
        array_param_too_deep(2);
    }

    std::regex expression;
    try {
        expression = std::regex(find.value.get_ptr());
    }
    catch (const std::regex_error& e) {
        value.set_string(e.what());
        return true;
    }
    try {
        const std::string original(value.toString());
        value = std::regex_search(original, expression) ? "1" : "";
    }
    catch (const std::regex_error&) {
        value = "";
    }
    return true;
}

bool string_encoded_array::_trim() {
	PFC_ASSERT(m_depth == 0);
	pfc::string8 old = value;
	value = ::trim(value);
	return !STR_EQUAL(value, old);
}

bool string_encoded_array::_wrap(const string_encoded_array &other) {
	PFC_ASSERT(m_depth == 0);
	if (other.m_depth != m_depth) {
		array_param_too_deep(2);
	}
	pfc::string8 temp;
	temp << other.get_pure_cvalue();
	temp << get_cvalue();
	temp << other.get_pure_cvalue();
	value = temp;
	return true;
}

bool string_encoded_array::_pad(const string_encoded_array &max_len, const string_encoded_array &padchar) {
    PFC_ASSERT(m_depth == 0);
    if (max_len.m_depth != m_depth) array_param_too_deep(2);
    if (padchar.m_depth != m_depth) array_param_too_deep(3);
    const int requested = max_len.get_numeric_value();
    if (requested < 0) {
        string_encoding_exception ex;
        ex << "Invalid formatter padding length.";
        throw ex;
    }
    const size_t max_length = static_cast<size_t>(requested);
    const size_t count = value.get_length();
    if (count >= max_length) return false;
    if (max_length > formatter_expansion_byte_limit || !padchar.value.get_length()) {
        string_encoding_exception ex;
        ex << "Invalid or excessive formatter padding.";
        throw ex;
    }
    const char pad_char = padchar.value[0];
    pfc::string8 padded = value;
    for (size_t i = count; i < max_length; ++i) padded.add_char(pad_char);
    value = padded;
    return true;
}

bool string_encoded_array::_pad_right(const string_encoded_array &max_len, const string_encoded_array &padchar) {
    PFC_ASSERT(m_depth == 0);
    if (max_len.m_depth != m_depth) array_param_too_deep(2);
    if (padchar.m_depth != m_depth) array_param_too_deep(3);
    const int requested = max_len.get_numeric_value();
    if (requested < 0) {
        string_encoding_exception ex;
        ex << "Invalid formatter padding length.";
        throw ex;
    }
    const size_t max_length = static_cast<size_t>(requested);
    const size_t count = value.get_length();
    if (count >= max_length) return false;
    if (max_length > formatter_expansion_byte_limit || !padchar.value.get_length()) {
        string_encoding_exception ex;
        ex << "Invalid or excessive formatter padding.";
        throw ex;
    }
    const char pad_char = padchar.value[0];
    pfc::string8 padded;
    for (size_t i = count; i < max_length; ++i) padded.add_char(pad_char);
    padded << value;
    value = padded;
    return true;
}

bool string_encoded_array::_strcmp(const string_encoded_array &other) {
	PFC_ASSERT(m_depth == 0);
	if (other.m_depth != m_depth) {
		array_param_too_deep(2);
	}
	if (STR_EQUAL(value, other.value)) {
		value = "1";
	}
	else {
		value = "";
	}
	return true;
}

bool string_encoded_array::_istrcmp(const string_encoded_array &other) {
	PFC_ASSERT(m_depth == 0);
	if (other.m_depth != m_depth) {
		array_param_too_deep(2);
	}
	if (pfc::stricmp_ascii(value, other.value) == 0) {
		value = "1";
	}
	else {
		value = "";
	}
	return true;
}

bool string_encoded_array::_strstr(const string_encoded_array &other) {
	PFC_ASSERT(m_depth == 0);
	if (other.m_depth != m_depth) {
		array_param_too_deep(2);
	}
	if (value.find_first(other.value) != pfc::infinite_size) {
		value = "1";
	}
	else {
		value = "";
	}
	return true;
}

bool string_encoded_array::_any() {
	PFC_ASSERT(m_depth == 1);
	bool result = false;
	const size_t count = get_width();
	for (size_t i = 0; i < count; i++) {
		if (sub_array[i].value.get_length() && !(sub_array[i].value.get_length() == 1 && sub_array[i].value[0] == '0')) {
			result = true;
			break;
		}
	}
	sub_array.force_reset();
	if (result) {
		value = "1";
	}
	else {
		value = "";
	}
	m_depth = 0;
	return true;
}

bool string_encoded_array::_all() {
	PFC_ASSERT(m_depth == 1);
	bool result = true;
	const size_t count = get_width();
	for (size_t i = 0; i < count; i++) {
		if (!(sub_array[i].value.get_length() && !(sub_array[i].value.get_length() == 1 && sub_array[i].value[0] == '0'))) {
			result = false;
			break;
		}
	}
	sub_array.force_reset();
	if (result) {
		value = "1";
	}
	else {
		value = "";
	}
	m_depth = 0;
	return true;
}

bool string_encoded_array::_count() {
	PFC_ASSERT(m_depth == 1);
	unsigned result = 0;
	const size_t count = get_width();
	bool valid = false;
	for (size_t i = 0; i < count; i++) {
		if (sub_array[i].value.get_length()) {
			valid = true;
			if (!(sub_array[i].value.get_length() == 1 && sub_array[i].value[0] == '0')) {
				result++;
			}
		}
	}
	if (!valid) {
		return false;
	}
	sub_array.force_reset();
	if (result) {
		value = "";
		value << result;
	}
	else {
		value = "";
	}
	m_depth = 0;
	return true;
}

bool string_encoded_array::_multi_if(const string_encoded_array &yes, const string_encoded_array &no) {
	PFC_ASSERT(m_depth == 0);
	if (value.get_length() && !(value.get_length() == 1 && value[0] == '0')) {
		value = yes.value;
	}
	else {
		value = no.value;
	}
	return true;
}

bool string_encoded_array::_multi_or(const string_encoded_array &other) {
	PFC_ASSERT(m_depth == 0);
	if (value.get_length() && !(value.get_length() == 1 && value[0] == '0')) {
	}
	else if (other.value.get_length() && !(other.value.get_length() == 1 && other.value[0] == '0')) {
		value = other.value;
	}
	else {
		value = "";
	}
	return true;
}

bool string_encoded_array::_multi_and(const string_encoded_array &other) {
	PFC_ASSERT(m_depth == 0);
	if (value.get_length() && !(value.get_length() == 1 && value[0] == '0') &&
		other.value.get_length() && !(other.value.get_length() == 1 && other.value[0] == '0')) {
		value = "1";
	}
	else {
		value = "";
	}
	return true;
}

bool string_encoded_array::_multi_not() {
	PFC_ASSERT(m_depth == 0);
	if (value.get_length() && !(value.get_length() == 1 && value[0] == '0')) {
		value = "";
	}
	else {
		value = "1";
	}
	return true;
}

bool string_encoded_array::_extend(const string_encoded_array &other) {
    if (other.m_depth != m_depth) {
        array_param_too_deep(2);
    }
    const size_t count = get_width();
    const size_t new_count = other.get_width();
    if (!new_count) return false;
    if (!has_array() || !other.has_array() || m_depth > encoded_array_depth_limit ||
            new_count > ~size_t(0) - count) {
        string_encoding_exception ex;
        ex << "Invalid array extension.";
        throw ex;
    }
    // Copy both inputs before publishing; the source may identify this array.
    pfc::array_t<string_encoded_array> staged;
    staged.set_size(count + new_count);
    for (size_t i = 0; i < count; ++i) staged[i] = sub_array[i];
    for (size_t i = 0; i < new_count; ++i) staged[count + i] = other.get_citem(i);
    sub_array.move_from(staged);
    dirty = true;
    return true;
}

bool string_encoded_array::_append(const string_encoded_array &other) {
    if (!has_array() || m_depth > encoded_array_depth_limit ||
            other.m_depth != m_depth - 1) {
        array_param_too_deep(2);
    }
    append_item(other);
    return true;
}

bool string_encoded_array::_contains(const string_encoded_array &other) {
	PFC_ASSERT(m_depth == 1);
	const size_t count = get_width(); 
	if (other.m_depth == 0) {
		bool result = false;
		for (size_t i = 0; i < count; i++) {
			if (STR_EQUAL(sub_array[i], other.value)) {
				result = true;
				break;
			}
		}
		set_value(result ? "1" : "");
		m_depth = 0;
	}
	else {
		if (other.m_depth != 1) {
			array_param_too_deep(2);
		}
		const size_t other_count = other.get_width();
		pfc::array_t<bool> results;
		results.set_size(other_count);
		for (size_t i = 0; i < other_count; i++) {
			results[i] = false;
			for (size_t j = 0; j < count; j++) {
				if (STR_EQUAL(sub_array[j], other.sub_array[i])) {
					results[i] = true;
					break;
				}
			}
		}
		sub_array.force_reset();
		for (size_t i = 0; i < other_count; i++) {
			sub_array.append_single(pfc::string8(results[i] ? "1" : "0"));
		}
	}
	return true;
}

bool string_encoded_array::_filter(const string_encoded_array& other) {
	PFC_ASSERT(m_depth == 1);
	bool removed = false;
	if (other.m_depth > 1) {
		array_param_too_deep(2);
	}
	else if (other.m_depth == 0) {
		removed = _filter_str(other);
	}
	else if (other.m_depth == 1) {
		size_t count = other.get_width();
		for (size_t i = 0; i < count; i++) {
			removed |= _filter_str(other.sub_array[i]);
		}
	}
	return removed;
}

bool string_encoded_array::_filter_str(const string_encoded_array& other) {
	PFC_ASSERT(m_depth == 1);
	size_t removed = 0;
	if (other.m_depth != 0) {
		array_param_too_deep(2);
	}
	else {
		size_t l = 0;
		size_t count = get_width();
		for (size_t i = 0; i < count; i++) {
			if (!STR_EQUAL(sub_array[i], other.value))
				sub_array[l++] = sub_array[i];
			else
				removed++;
		}
		count -= removed;
		sub_array.set_size(count);
	}
	return (bool)removed;
}
bool string_encoded_array::_multi_len() {
	PFC_ASSERT(m_depth == 0);
	size_t length = value.get_length();
	value.reset();
	value << length;
	return true;
}

bool string_encoded_array::_multi_longest(const string_encoded_array& other) {
	PFC_ASSERT(m_depth == 0);
	if (other.m_depth) {
		array_param_too_deep(2);
	}
	if (value.get_length() < other.value.get_length()) {
		value = other.value;
		return true;
	}
	else {
		return false;
	}
}
bool string_encoded_array::_multi_cut(const string_encoded_array& other) {
	PFC_ASSERT(m_depth == 0);
	if (other.m_depth) {
		array_param_too_deep(2);
	}
	size_t len = value.get_length();
	size_t maxlen = other.get_numeric_value();
	if (maxlen >= len) {
		return false;
	}
	value = substr(value, 0, maxlen);
	return true;
}

bool string_encoded_array::_multi_left(const string_encoded_array& other) {
	PFC_ASSERT(m_depth == 0);
	if (other.m_depth) {
		array_param_too_deep(2);
	}
	size_t len = value.get_length();
	size_t ask = other.get_numeric_value();
	if (ask >= len) {
		return false;
	}
	value = substr(value, 0, ask);
	return true;
}

bool string_encoded_array::_multi_right(const string_encoded_array& other) {
	PFC_ASSERT(m_depth == 0);
	if (other.m_depth) {
		array_param_too_deep(2);
	}
	size_t len = value.get_length();
	size_t ask = other.get_numeric_value();
	if (ask >= len) {
		return false;
	}
	value = substr(value, len - ask);
	return true;
}

bool string_encoded_array::_multi_greater(const string_encoded_array& other) {
	PFC_ASSERT(m_depth == 0);
	if (other.m_depth) {
		array_param_too_deep(2);
	}
	int me_num = get_numeric_value();
	int other_num = other.get_numeric_value();
	if (me_num > other_num) {
		value = "1";
	}
	else {
		value = "";
	}
	return true;
}

bool string_encoded_array::_multi_longer(const string_encoded_array& other) {
	PFC_ASSERT(m_depth == 0);
	if (other.m_depth) {
		array_param_too_deep(2);
	}
	if (value.get_length() > other.value.get_length()) {
		value = "1";
	}
	else {
		value = "";
	}
	return true;
}

bool string_encoded_array::_multi_add(const string_encoded_array& other) {
	PFC_ASSERT(m_depth == 0);
	if (other.m_depth) {
		array_param_too_deep(2);
	}
	double me_num = get_numeric_double_value();
	double other_num = other.get_numeric_double_value();
	PRINTDOUBLE(value, me_num + other_num);
	return true;
}

bool string_encoded_array::_multi_sub(const string_encoded_array& other) {
	PFC_ASSERT(m_depth == 0);
	if (other.m_depth) {
		array_param_too_deep(2);
	}
	double me_num = get_numeric_double_value();
	double other_num = other.get_numeric_double_value();
	PRINTDOUBLE(value, me_num - other_num);
	return true;
}

bool string_encoded_array::_multi_mul(const string_encoded_array& other) {
	PFC_ASSERT(m_depth == 0);
	if (other.m_depth) {
		array_param_too_deep(2);
	}
	double me_num = get_numeric_double_value();
	double other_num = other.get_numeric_double_value();
	PRINTDOUBLE(value, me_num * other_num);
	return true;
}

bool string_encoded_array::_multi_div(const string_encoded_array& other) {
	PFC_ASSERT(m_depth == 0);
	if (other.m_depth) {
		array_param_too_deep(2);
	}
	int me_num = get_numeric_value();
	int other_num = other.get_numeric_value();
    if (other_num == 0 || (me_num == (std::numeric_limits<int>::min)() && other_num == -1)) {
        string_encoding_exception ex;
        ex << "Invalid integer division.";
        throw ex;
    }
    pfc::string8 quotient;
    quotient << (me_num / other_num);
    value = quotient;
	return true;
}

bool string_encoded_array::_multi_divd(const string_encoded_array& other) {
	PFC_ASSERT(m_depth == 0);
	if (other.m_depth) {
		array_param_too_deep(2);
	}
	double me_num = get_numeric_double_value();
	double other_num = other.get_numeric_double_value();
	if (me_num == 0) {
		value = "0";
	}
	else if (other_num == 0) {
		PRINTDOUBLE(value, me_num);
	}
	else {
		PRINTDOUBLE(value, me_num / other_num);
	}
	return true;
}

bool string_encoded_array::_multi_mod(const string_encoded_array& other) {
	PFC_ASSERT(m_depth == 0);
	if (other.m_depth) {
		array_param_too_deep(2);
	}
	double me_num = get_numeric_double_value();
	double other_num = other.get_numeric_double_value();
    if (other_num == 0) {
        string_encoding_exception ex;
        ex << "Invalid modulo divisor.";
        throw ex;
    }
    PRINTDOUBLE(value, std::fmod(me_num, other_num));
	return true;
}

bool string_encoded_array::_multi_round(const string_encoded_array& other) {
	PFC_ASSERT(m_depth == 0);
	if (other.m_depth) {
		array_param_too_deep(2);
	}
	double me_num = get_numeric_double_value();
    const int sigdigs = other.get_numeric_value();
    if (sigdigs < 0 || sigdigs > std::numeric_limits<double>::max_exponent10) {
        string_encoding_exception ex;
        ex << "Invalid rounding precision.";
        throw ex;
    }
    if (me_num == 0) return false;
    const double multiplier = std::pow(10.0, sigdigs);
    const double scaled = me_num * multiplier;
    if (!std::isfinite(scaled)) {
        string_encoding_exception ex;
        ex << "Rounding scale overflow.";
        throw ex;
    }
    const double rounded = std::round(scaled) / multiplier;
    PRINTDOUBLE(value, rounded == 0 ? 0.0 : rounded);
	return true;
}

bool string_encoded_array::_multi_min(const string_encoded_array& other) {
	PFC_ASSERT(m_depth == 0);
	if (other.m_depth) {
		array_param_too_deep(2);
	}
	double me_num = get_numeric_double_value();
	double other_num = other.get_numeric_double_value();
	if (me_num <= other_num) {
		return false;
	}
	else {
		PRINTDOUBLE(value, other_num);
		return true;
	}
}

bool string_encoded_array::_multi_max(const string_encoded_array& other) {
	PFC_ASSERT(m_depth == 0);
	if (other.m_depth) {
		array_param_too_deep(2);
	}
	double me_num = get_numeric_double_value();
	double other_num = other.get_numeric_double_value();
	if (me_num >= other_num) {
		return false;
	}
	else {
		PRINTDOUBLE(value, other_num);
		return true;
	}
}

bool string_encoded_array::_sum() {
	PFC_ASSERT(m_depth == 1);
	double result = 0;
	const size_t count = get_width();
	bool valid = false;
	for (size_t i = 0; i < count; i++) {
		if (sub_array[i].value.get_length()) {
			valid = true;
		}
		result += sub_array[i].get_numeric_double_value();
	}
	if (!valid) {
		return false;
	}
	PRINTDOUBLE(value, result);
	sub_array.force_reset();
	m_depth = 0;
	return true;
}

pfc::string8 string_encoded_array::print() const {
	if (has_array()) {
		string_encoded_array x(value);
		x.limit_depth(1);
		const pfc::string8 delim = "; ";
		x.join(delim);
		return x.get_pure_cvalue();
	}
	else {
		return get_pure_cvalue();
	}
}

pfc::string8 string_encoded_array::print_raw() const {
	pfc::string8 result;
	if (m_depth == 0) {
		for (size_t i = 0; i < value.get_length(); i++) {
			if (value[i] == LIST_SEP_PRETTY || value[i] == LIST_START_PRETTY || value[i] == LIST_END_PRETTY) {
				result.add_char('\\');
			}
			result.add_char(value[i]);
		}
	}
	else {
		result.add_char(LIST_START_PRETTY);
		const size_t count = get_width();
		for (size_t i = 0; i < count; i++) {
			const auto part = sub_array[i].print_raw();
			//if (part.get_length()) {
				result << part;
				if (i != count - 1) {
					result.add_char(LIST_SEP_PRETTY);
				}
			//}
		}
		result.add_char(LIST_END_PRETTY);
	}
	return result;
}

bool string_encoded_array::has_diffs(string_encoded_array new_value) {
	bool bres = false;
	if (has_blank() == true && new_value.has_blank() == true)
		return false;

	if (has_array() && new_value.has_array()) {
		return (!STR_EQUAL(print(), new_value.print()));
	}
	else if (!has_array() && new_value.has_array()) {
		return !STR_EQUAL(print(), new_value.print());
	}
	else if (has_array() && !new_value.has_array()) {
		bool str_win_equal = STR_EQUAL(print(), pfc::lineEndingsToWin(new_value.print()));
		return !str_win_equal;
	}
	else if (!has_array() && !new_value.has_array()) {
		bool str_win_equal = STR_EQUAL(print(), pfc::lineEndingsToWin(new_value.print()));
		return !str_win_equal;
	}
	else {
		PFC_ASSERT(false);
	}
	return bres;
}

bool string_encoded_array::has_blank() {
	return !print().get_length();
}
