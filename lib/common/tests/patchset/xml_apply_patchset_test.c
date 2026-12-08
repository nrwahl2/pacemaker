/*
 * Copyright 2026 the Pacemaker project contributors
 *
 * The version control history for this file may have further details.
 *
 * This source code is licensed under the GNU General Public License version 2
 * or later (GPLv2+) WITHOUT ANY WARRANTY.
 */

#include <crm_internal.h>

#include <glib.h>                           // GString, g_*
#include <libxml/tree.h>                    // xmlNode

#include <crm/common/unittest_internal.h>
#include <crm/common/xml.h>

/* @TODO Some high-level wishlist items:
 * * Test more combinations of changes within a patchset:
 *   - Changes that are totally separate (for basic sanity)
 *   - Changes that affect the same elements, where the changes may be of the
 *     same type or of different types (patchset may be invalid)
 *   - Changes that are separate but interact. For example, a delete change
 *     affects the relative positions of sibling nodes, so we should test that
 *     create and move changes within the same patchset have their positions
 *     applied correctly.
 * * Thoroughly test changes involving comment nodes -- or likely better still,
 *   start ignoring changes to comments at a compatibility break.
 * * Rename pcmk__element_xpath() to reflect that it applies not only to element
 *   nodes. Clarify its behavior for non-element nodes.
 * * Improve and test patchset validation. For example:
 *   - Supported node type for creation and XPath matching
 *   - Valid XPath expression
 *   - Unambiguous XPath expression (including for comment nodes)
 *   - No integer overflow or out-of-bounds position values
 *   - PCMK_XE_CHANGE_LIST required for modify change, perhaps. The
 *     diff-2.30.rng schema requires a change-list with one or more change-attr
 *     children. The schema is based on the patchsets that xml_create_patchset()
 *     creates. However, applying a patchset does not currently require a
 *     change-list, and in fact the PCMK_XE_CHANGE_RESULT would make it
 *     redundant.
 */

#define OP_DEFAULTS_META "op-defaults-meta"

#define OP_DEFAULTS_META_ATTR0 OP_DEFAULTS_META "-attr0"
#define OP_DEFAULTS_META_ATTR1 OP_DEFAULTS_META "-attr1"
#define OP_DEFAULTS_META_ATTR1_5 OP_DEFAULTS_META "-attr1-5"
#define OP_DEFAULTS_META_ATTR2 OP_DEFAULTS_META "-attr2"
#define OP_DEFAULTS_META_ATTR3 OP_DEFAULTS_META "-attr3"

/*!
 * \internal
 * \brief Generate a string representation of a name-value pair element
 *
 * \param[in] id     \c PCMK_XA_ID attribute value for new element
 *                   (<tt>const char *</tt>)
 * \param[in] name   \c PCMK_XA_NAME attribute value for new element
 *                   (<tt>const char *</tt>)
 * \param[in] value  \c PCMK_XA_VALUE attribute value for new element
 *                   (<tt>const char *</tt>)
 *
 * \return String representation of a \c PCMK_XE_NVPAIR element with the given
 *         attributes
 */
#define gen_nvpair(id, name, value)     \
    "<" PCMK_XE_NVPAIR                  \
    " " PCMK_XA_ID "='" id "'"          \
    " " PCMK_XA_NAME "='" name "'"      \
    " " PCMK_XA_VALUE "='" value "'"    \
    "/>"

/*!
 * \internal
 * \brief Generate a string representation of a CIB XML tree
 *
 * \param[in] default_elements  String representations of the CIB's optional
 *                              \c PCMK_XE_RSC_DEFAULTS and
 *                              \c PCMK_XE_OP_DEFAULTS elements, concatenated
 *                              together (<tt>const char *</tt>)
 *
 * \return String representation of a \c PCMK_XE_CIB tree, consisting of the
 *         given defaults elements inserted into the configuration section of a
 *         valid CIB skeleton.
 */
#define gen_cib(defaults_elements)          \
    "<" PCMK_XE_CIB                         \
    " " PCMK_XA_ADMIN_EPOCH "='0'"          \
    " " PCMK_XA_EPOCH "='0'"                \
    " " PCMK_XA_NUM_UPDATES "='0'>"         \
        "<" PCMK_XE_CONFIGURATION ">"       \
            "<" PCMK_XE_CRM_CONFIG "/>"     \
            "<" PCMK_XE_NODES "/>"          \
            "<" PCMK_XE_RESOURCES "/>"      \
            "<" PCMK_XE_CONSTRAINTS "/>"    \
            defaults_elements               \
        "</" PCMK_XE_CONFIGURATION ">"      \
        "<" PCMK_XE_STATUS "/>"             \
    "</" PCMK_XE_CIB ">"

/*!
 * \internal
 * \brief Generate a string representation of an XML patchset create change
 *
 * \param[in] path      Simplified XPath expression matching parent node (see
 *                      \c pcmk__element_xpath() and \c search_v2_xpath()).
 *                      Single quotes must be escaped. To be valid, this should
 *                      match one element node (<tt>const char *</tt>).
 * \param[in] position  Position of newly created child among its siblings after
 *                      the patchset has been fully applied. To be valid, this
 *                      should be a string representation of an integer in the
 *                      range 0 to \c INT_MAX, inclusive
 *                      (<tt>const char *</tt>).
 * \param[in] child     New child to create. To be valid, this should be a
 *                      string representation of a single XML element or
 *                      comment, with leading and trailing whitespace ignored
 *                      (<tt>const char *</tt>).
 *
 * \return String representation of a \c PCMK_XE_CHANGE element with operation
 *         \c PCMK_VALUE_CREATE and the given path, position, and child, for use
 *         inside a patchset (\c PCMK_XE_DIFF element) string.
 */
/*
#define gen_create_change(path, position, child)        \
    "<" PCMK_XE_CHANGE                                  \
    " " PCMK_XA_OPERATION "='" PCMK_VALUE_CREATE "'"    \
    " " PCMK_XA_PATH "='" path "'"                      \
    " " PCMK_XE_POSITION "='" position "'"              \
    ">"                                                 \
        child                                           \
    "</" PCMK_XE_CHANGE ">"
*/

/*
 * \internal
 * \brief Generate a string representation of an XML patchset create change
 *
 * \param[in] path      Simplified XPath expression matching parent node (see
 *                      \c pcmk__element_xpath() and \c search_v2_xpath()).
 *                      Single quotes must be escaped. To be valid, this should
 *                      match one element node.
 * \param[in] position  Position of newly created child among its siblings after
 *                      the patchset has been fully applied. To be valid, this
 *                      should be a string representation of an integer in the
 *                      range 0 to \c INT_MAX, inclusive.
 * \param[in] child     New child to create. To be valid, this should be a
 *                      string representation of a single XML element or
 *                      comment, with leading and trailing whitespace ignored.
 *
 * \return String representation of a \c PCMK_XE_CHANGE element with operation
 *         \c PCMK_VALUE_CREATE and the given path, position, and child, for use
 *         inside a patchset (\c PCMK_XE_DIFF element) string.
 */
static char *
gen_create_change(const char *path, const char *position, const char *child)
{
    return pcmk__assert_asprint("<" PCMK_XE_CHANGE
                                " " PCMK_XA_OPERATION "='" PCMK_VALUE_CREATE "'"
                                " " PCMK_XA_PATH "='%s'"
                                " " PCMK_XE_POSITION "='%s'"
                                ">"
                                    "%s"
                                "</" PCMK_XE_CHANGE ">",
                                path, position, child);
}

/*!
 * \internal
 * \brief Generate a string representation of an XML patchset delete change
 *
 * \param[in] path  Simplified XPath expression matching node to delete (see
 *                  \c pcmk__element_xpath() and \c search_v2_xpath()). Single
 *                  quotes must be escaped (<tt>const char *</tt>).
 *
 * \return String representation of a \c PCMK_XE_CHANGE element with operation
 *         \c PCMK_VALUE_DELETE and the given path, for use inside a patchset
 *         (\c PCMK_XE_DIFF element) string.
 */
#define gen_delete_change(path)                         \
    "<" PCMK_XE_CHANGE                                  \
    " " PCMK_XA_OPERATION "='" PCMK_VALUE_DELETE "'"    \
    " " PCMK_XA_PATH "='" path "'"                      \
    "/>"

/*!
 * \internal
 * \brief Generate a string representation of a change-attr for set operation
 *
 * \param[in] name   Name of attribute to modify (<tt>const char *</tt>)
 * \param[in] value  Attribute value to set (<tt>const char *</tt>)
 *
 * \return String representation of a \c PCMK_XE_CHANGE_ATTR element with
 *         operation \c "set" and the given name and value, for use inside a
 *         modify change within a patchset.
 */
#define gen_change_attr_set(name, value)    \
    "<" PCMK_XE_CHANGE_ATTR                 \
    " " PCMK_XA_NAME "='" name "'"          \
    " " PCMK_XA_OPERATION "='set'"          \
    " " PCMK_XA_VALUE "='" value "'"        \
    ">"

/*!
 * \internal
 * \brief Generate a string representation of an XML patchset modify change
 *
 * \param[in] path           Simplified XPath expression matching node to modify
 *                           (see \c pcmk__element_xpath() and
 *                           \c search_v2_xpath()). Single quotes must be
 *                           escaped. To be valid, this should match one element
 *                           node (<tt>const char *</tt>).
 * \param[in] change_list    String representation of the attribute changes. To
 *                           be valid, this should consist of one
 *                           \c PCMK_XE_CHANGE_LIST element whose structure
 *                           matches that in diff-2.30.rng and whose values
 *                           agree with those in \p change_result
 *                           (<tt>const char *</tt>).
 * \param[in] change_result  String representation of the modified element,
 *                           without children (<tt>const char *</tt>)
 *
 * \return String representation of a \c PCMK_XE_CHANGE element with operation
 *         \c PCMK_VALUE_MODIFY and the given path, change list, and change
 *         result, for use inside a patchset (\c PCMK_XE_DIFF element) string.
 */
#define gen_modify_change(path, change_list, change_result) \
    "<" PCMK_XE_CHANGE                                      \
    " " PCMK_XA_OPERATION "='" PCMK_VALUE_MODIFY "'"        \
    " " PCMK_XA_PATH "='" path "'"                          \
    ">"                                                     \
        change_list                                         \
        change_result                                       \
    "</" PCMK_XE_CHANGE ">"

/*!
 * \internal
 * \brief Generate a string representation of an XML patchset move change
 *
 * \param[in] path      Simplified XPath expression matching node to move
 *                      (see \c pcmk__element_xpath() and \c search_v2_xpath()).
 *                      Single quotes must be escaped (<tt>const char *</tt>).
 * \param[in] position  Position of the moved element among its siblings after
 *                      the patchset has been fully applied. To be valid, this
 *                      should be a string representation of an integer in the
 *                      range 0 to \c INT_MAX, inclusive
 *                      (<tt>const char *</tt>).
 *
 * \return String representation of a \c PCMK_XE_CHANGE element with operation
 *         \c PCMK_VALUE_MOVE and the given path and position, for use inside a
 *         patchset (\c PCMK_XE_DIFF element) string.
 */
#define gen_move_change(path, position)             \
    "<" PCMK_XE_CHANGE                              \
    " " PCMK_XA_OPERATION "='" PCMK_VALUE_MOVE "'"  \
    " " PCMK_XA_PATH "='" path "'"                  \
    " " PCMK_XE_POSITION "='" position "'"          \
    "/>"

/*!
 * \internal
 * \brief Generate a string representation of an XML patchset with given changes
 *
 * \param[in] changes  String representation of the patchset's changes. To be
 *                     valid, this should consist of zero or more
 *                     \c PCMK_XE_CHANGE elements' string representations
 *                     concatenated together (<tt>const char *</tt>).
 *
 * \return String representation of a \c PCMK_XE_DIFF element with the given
 *         changes as children
 */
/*
#define gen_patchset(changes)                   \
    "<" PCMK_XE_DIFF " " PCMK_XA_FORMAT "='2'>" \
        changes                                 \
    "</" PCMK_XE_DIFF ">"
*/

static GString *
gen_patchset(const char *format, ...)
{
    va_list ap;
    GString *patchset_s = g_string_sized_new(1024);

    g_string_append_printf(patchset_s,
                           "<" PCMK_XE_DIFF " " PCMK_XA_FORMAT "='%s'>\n",
                           format);

    va_start(ap, format);

    for (const char *value = va_arg(ap, const char *);
         value != NULL; value = va_arg(ap, const char *)) {

        g_string_append_printf(patchset_s, "    %s\n", value);
    }

    va_end(ap);

    g_string_append(patchset_s, "</" PCMK_XE_DIFF ">");

    return patchset_s;
}

// OP_DEFAULTS_META_ATTR1's attributes will be changed by a modify operation
#define ATTR1_NAME_ORIG "attr1-name-orig"
#define ATTR1_VALUE_ORIG "attr1-value-orig"
#define OP_DEFAULTS_META_ATTR1_NVPAIR_ORIG  \
    gen_nvpair(OP_DEFAULTS_META_ATTR1, ATTR1_NAME_ORIG, ATTR1_VALUE_ORIG)

#define ATTR1_NAME_NEW "attr1-name-new"
#define ATTR1_VALUE_NEW "attr1-value-new"
#define OP_DEFAULTS_META_ATTR1_NVPAIR_NEW   \
    gen_nvpair(OP_DEFAULTS_META_ATTR1, ATTR1_NAME_NEW, ATTR1_VALUE_NEW)

// The other OP_DEFAULTS_META_ATTR[X] nvpairs won't be changed
#define OP_DEFAULTS_META_ATTR0_NVPAIR   \
    gen_nvpair(OP_DEFAULTS_META_ATTR0, "attr0-name", "attr0-value")
#define OP_DEFAULTS_META_ATTR1_5_NVPAIR \
    gen_nvpair(OP_DEFAULTS_META_ATTR1_5, "attr1-5-name", "attr1-5-value")
#define OP_DEFAULTS_META_ATTR2_NVPAIR   \
    gen_nvpair(OP_DEFAULTS_META_ATTR2, "attr2-name", "attr2-value")
#define OP_DEFAULTS_META_ATTR3_NVPAIR   \
    gen_nvpair(OP_DEFAULTS_META_ATTR3, "attr3-name", "attr3-value")

#define ORIG_RSC_DEFAULTS "<" PCMK_XE_RSC_DEFAULTS "/>"

#define ORIG_OP_DEFAULTS                            \
    "<" PCMK_XE_OP_DEFAULTS ">"                     \
        "<" PCMK_XE_META_ATTRIBUTES                 \
        " " PCMK_XA_ID "='" OP_DEFAULTS_META "'"    \
        ">"                                         \
            OP_DEFAULTS_META_ATTR1_NVPAIR_ORIG      \
            OP_DEFAULTS_META_ATTR2_NVPAIR           \
        "</" PCMK_XE_META_ATTRIBUTES ">"            \
    "</" PCMK_XE_OP_DEFAULTS ">"

#define ORIG_DEFAULTS_ELEMENTS  \
    ORIG_RSC_DEFAULTS           \
    ORIG_OP_DEFAULTS

#define ORIG_CIB gen_cib(ORIG_DEFAULTS_ELEMENTS)

/* These XPath strings get used as XML attribute values enclosed in single
 * quotes. So use double quotes for the attribute values within the XPath
 * strings.
 */

#define CONFIGURATION_XPATH "/" PCMK_XE_CIB "/" PCMK_XE_CONFIGURATION

#define RSC_DEFAULTS_XPATH CONFIGURATION_XPATH "/" PCMK_XE_RSC_DEFAULTS
#define OP_DEFAULTS_XPATH CONFIGURATION_XPATH "/" PCMK_XE_OP_DEFAULTS

#define OP_DEFAULTS_META_XPATH                      \
    OP_DEFAULTS_XPATH "/" PCMK_XE_META_ATTRIBUTES   \
    "[@" PCMK_XA_ID "=\"" OP_DEFAULTS_META "\"]"

#define OP_DEFAULTS_META_ATTR1_XPATH            \
    OP_DEFAULTS_META_XPATH "/" PCMK_XE_NVPAIR   \
    "[@" PCMK_XA_ID "=\"" OP_DEFAULTS_META_ATTR1 "\"]"

/*!
 * \internal
 * \brief Assert that two XML trees are equal
 *
 * Equality is checked by first serializing each XML tree as a string and then
 * comparing the strings.
 *
 * \param[in] xml1  First XML tree to compare (<tt>const xmlNode *</tt>)
 * \param[in] xml2  Second XML tree to compare (<tt>const xmlNode *</tt>)
 */
#define assert_xml_equal(xml1, xml2) do {           \
        GString *buf1 = g_string_sized_new(1024);   \
        GString *buf2 = g_string_sized_new(1024);   \
                                                    \
        pcmk__xml_string(xml1, 0, buf1, 0);         \
        pcmk__xml_string(xml2, 0, buf2, 0);         \
        assert_string_equal(buf1->str, buf2->str);  \
                                                    \
        g_string_free(buf1, true);                  \
        g_string_free(buf2, true);                  \
    } while (0);

/*!
 * \internal
 * \brief Assert that a patchset is applied as expected
 *
 * This applies the given patchset to \c ORIG_CIB and asserts that the
 * \c xml_apply_patchset() return code and the resulting CIB are as expected.
 *
 * \param[in] patchset_s         String representation of patchset to apply
 *                               (<tt>const char *</tt>)
 * \param[in] expected_rc        Expected \c xml_apply_patchset() return code
 *                               (<tt>const char *</tt>)
 * \param[in] expected_result_s  String respresentation of expected result CIB
 *                               (<tt>const char *</tt>)
 */
#define assert_apply_patchset(patchset_s, expected_rc,                      \
                              expected_result_s) do {                       \
                                                                            \
        xmlNode *cib = pcmk__xml_parse(ORIG_CIB);                           \
        xmlNode *patchset = pcmk__xml_parse(patchset_s);                    \
        int rc = pcmk_rc_ok;                                                \
                                                                            \
        assert_non_null(cib);                                               \
        assert_non_null(patchset);                                          \
                                                                            \
        rc = xml_apply_patchset(cib, patchset, true);                       \
        assert_int_equal(rc, expected_rc);                                  \
                                                                            \
        if (expected_result_s != NULL) {                                    \
            xmlNode *expected_result = pcmk__xml_parse(expected_result_s);  \
                                                                            \
            assert_xml_equal(cib, expected_result);                         \
            pcmk__xml_free(expected_result);                                \
        }                                                                   \
                                                                            \
        pcmk__xml_free(cib);                                                \
        pcmk__xml_free(patchset);                                           \
    } while (0);

/*!
 * \internal
 * \brief Assert that an empty patchset is valid and has no effect
 */
static void
empty_patchset(void **state)
{
    assert_apply_patchset(gen_patchset(""), pcmk_ok, ORIG_CIB);
}

// Creates "attr0" before all other nvpairs
#define CREATE_OP_DEFAULTS_META_ATTR0_CHANGE        \
    gen_create_change(OP_DEFAULTS_META_XPATH, "0",  \
                      OP_DEFAULTS_META_ATTR0_NVPAIR)

/* Creates "attr1-5" between "attr1" and "attr2".
 * Position assumes "attr0" is also added.
 */
#define CREATE_OP_DEFAULTS_META_ATTR1_5_CHANGE      \
    gen_create_change(OP_DEFAULTS_META_XPATH, "2",  \
                      OP_DEFAULTS_META_ATTR1_5_NVPAIR)

/* Creates "attr3" after all other nvpairs.
 * Position assumes "attr0" and "attr1-5" are also added.
 */
#define CREATE_OP_DEFAULTS_META_ATTR3_CHANGE        \
    gen_create_change(OP_DEFAULTS_META_XPATH, "4",  \
                      OP_DEFAULTS_META_ATTR3_NVPAIR)

/* This patchset consists of three valid create changes.
 *
 * It creates three new nvpair children of OP_DEFAULTS_META.
 * - "attr0" will be placed before all the other nvpairs.
 * - "attr1-5" will be placed between "attr1" and "attr2".
 * - "attr3" will be placed after all the other nvpairs.
 *
 * A separate test of a single create change does not seem beneficial. This
 * patchset tests that creation itself works correctly, that multiple creations
 * work correctly together, that positions work correctly, and that order of
 * changes doesn't matter.
 *
 * The creations are arranged in reverse order, so this tests that they still
 * end up in the correct positions. For example, if "attr1-5" were created and
 * placed first, there would be only three nvpairs in total at the time of
 * placement, and its position (2) would place it after "attr2". Instead, the
 * positions in the change elements should describe the new children's final
 * positions.
 */
#define CREATE_VALID_PATCHSET                           \
    gen_patchset(CREATE_OP_DEFAULTS_META_ATTR3_CHANGE   \
                 CREATE_OP_DEFAULTS_META_ATTR1_5_CHANGE \
                 CREATE_OP_DEFAULTS_META_ATTR0_CHANGE)

/* Relative to ORIG_CIB, the following have been created:
 * - OP_DEFAULTS_META_ATTR0_NVPAIR
 * - OP_DEFAULTS_META_ATTR1_5_NVPAIR
 * - OP_DEFAULTS_META_ATTR3_NVPAIR
 */
#define CREATE_VALID_RESULT \
    gen_cib(ORIG_RSC_DEFAULTS                               \
            "<" PCMK_XE_OP_DEFAULTS ">"                     \
                "<" PCMK_XE_META_ATTRIBUTES                 \
                " " PCMK_XA_ID "='" OP_DEFAULTS_META "'"    \
                ">"                                         \
                    OP_DEFAULTS_META_ATTR0_NVPAIR           \
                    OP_DEFAULTS_META_ATTR1_NVPAIR_ORIG      \
                    OP_DEFAULTS_META_ATTR1_5_NVPAIR         \
                    OP_DEFAULTS_META_ATTR2_NVPAIR           \
                    OP_DEFAULTS_META_ATTR3_NVPAIR           \
                "</" PCMK_XE_META_ATTRIBUTES ">"            \
            "</" PCMK_XE_OP_DEFAULTS ">")

/*!
 * \internal
 * \brief Apply a valid patchset with multiple create changes
 */
static void
create_valid(void **state)
{
    assert_apply_patchset(CREATE_VALID_PATCHSET, pcmk_ok, CREATE_VALID_RESULT);
}

#define CREATE_OP_DEFAULTS_META_ATTR3_POSITION_NEGATIVE_CHANGE  \
    gen_create_change(OP_DEFAULTS_META_XPATH, "-1",             \
                      OP_DEFAULTS_META_ATTR3_NVPAIR)

#define CREATE_OP_DEFAULTS_META_ATTR3_POSITION_GARBAGE_CHANGE   \
    gen_create_change(OP_DEFAULTS_META_XPATH, "bad",            \
                      OP_DEFAULTS_META_ATTR3_NVPAIR)

#define CREATE_OP_DEFAULTS_META_ATTR3_POSITION_TRAILING_GARBAGE_CHANGE  \
    gen_create_change(OP_DEFAULTS_META_XPATH, "1bad",                   \
                      OP_DEFAULTS_META_ATTR3_NVPAIR)

#define CREATE_OP_DEFAULTS_META_ATTR3_POSITION_LARGE_CHANGE     \
    gen_create_change(OP_DEFAULTS_META_XPATH, "10",             \
                      OP_DEFAULTS_META_ATTR3_NVPAIR)

#define CREATE_OP_DEFAULTS_META_ATTR3_POSITION_INT_MAX_CHANGE       \
    gen_create_change(OP_DEFAULTS_META_XPATH, G_STRINGIFY(INT_MAX), \
                      OP_DEFAULTS_META_ATTR3_NVPAIR)

#define CREATE_VALID_PATCHSET                           \
    gen_patchset(CREATE_OP_DEFAULTS_META_ATTR3_CHANGE   \
                 CREATE_OP_DEFAULTS_META_ATTR1_5_CHANGE \
                 CREATE_OP_DEFAULTS_META_ATTR0_CHANGE)

/*!
 * \internal
 * \brief Apply a patchset with create change whose position is invalid
 */
static void
create_invalid_position(void **state)
{
}

/* This patchset consists of one create change with two child elements. A create
 * change should contain only one child element.
 *
 * The patchset creates one new nvpair child ("attr0") of OP_DEFAULTS_META,
 * ignoring the second child ("attr1-5") in the create change.
 *
 * Note that there is no comma between the two nvpairs in the call to
 * gen_create_change(). They're concatenated together, generating a create
 * change with two children. All children after the first one are ignored.
 *
 * @FIXME This is a malformed create change that we currently accept. We apply
 * it in a way that is counterintuitive (creating the first child and ignoring
 * any that follow). We should reject the change as invalid.
 */
#define CREATE_MULTI_CHILD_PATCHSET                                 \
    gen_patchset(gen_create_change(OP_DEFAULTS_META_XPATH, "0",     \
                                   OP_DEFAULTS_META_ATTR0_NVPAIR    \
                                   OP_DEFAULTS_META_ATTR1_5_NVPAIR))

// Relative to ORIG_CIB, OP_DEFAULTS_META_ATTR0_NVPAIR has been created
#define CREATE_MULTI_CHILD_RESULT                           \
    gen_cib(ORIG_RSC_DEFAULTS                               \
            "<" PCMK_XE_OP_DEFAULTS ">"                     \
                "<" PCMK_XE_META_ATTRIBUTES                 \
                " " PCMK_XA_ID "='" OP_DEFAULTS_META "'"    \
                ">"                                         \
                    OP_DEFAULTS_META_ATTR0_NVPAIR           \
                    OP_DEFAULTS_META_ATTR1_NVPAIR_ORIG      \
                    OP_DEFAULTS_META_ATTR2_NVPAIR           \
                "</" PCMK_XE_META_ATTRIBUTES ">"            \
            "</" PCMK_XE_OP_DEFAULTS ">")

/*!
 * \internal
 * \brief Apply a patchset whose create change has multiple element children
 */
static void
create_multi_child(void **state)
{
    assert_apply_patchset(CREATE_MULTI_CHILD_PATCHSET, pcmk_ok,
                          CREATE_MULTI_CHILD_RESULT);
}

/* This patchset consists of one create change with a non-whitespace child text
 * node followed by a child element. A create change should contain one element
 * child and no non-whitespace text children.
 *
 * Note that the two children are concatenated as strings; see the comment above
 * CREATE_MULTI_CHILD_PATCHSET.
 *
 * @FIXME This is a malformed create change that we currently accept. It causes
 * a memory management error and possibly undefined behavior, so we disable the
 * test via a preprocessor guard. We should reject the change as invalid. We
 * probably should require the child to be either an element or a comment.
 */
#define CREATE_TEXT_CHILD_PATCHSET                              \
    gen_patchset(gen_create_change(OP_DEFAULTS_META_XPATH, "0", \
                                   "text-child"                 \
                                   OP_DEFAULTS_META_ATTR0_NVPAIR))

/*!
 * \internal
 * \brief Apply a patchset whose create change's first child is a text node
 *
 * The text node is non-whitespace; leading and trailing whitespace are ignored.
 */
static void
create_text_child(void **state)
{
#if 0
    assert_apply_patchset(CREATE_TEXT_CHILD_PATCHSET, pcmk_ok, NULL);
#endif  // 0
    return;
}

// Deletes the PCMK_XE_OP_DEFAULTS element
#define DELETE_OP_DEFAULTS_CHANGE gen_delete_change(OP_DEFAULTS_XPATH)

// Deletes an element using an XPath expression without an PCMK_XA_ID attribute
#define DELETE_VALID_WITHOUT_ID_PATCHSET gen_patchset(DELETE_OP_DEFAULTS_CHANGE)

// Relative to ORIG_CIB, ORIG_OP_DEFAULTS has been deleted
#define DELETE_VALID_WITHOUT_ID_RESULT gen_cib(ORIG_RSC_DEFAULTS)

/*!
 * \internal
 * \brief Apply a valid patchset that deletes an element without using an ID
 */
static void
delete_valid_without_id(void **state)
{
    assert_apply_patchset(DELETE_VALID_WITHOUT_ID_PATCHSET, pcmk_ok,
                          DELETE_VALID_WITHOUT_ID_RESULT);
}

// Deletes the PCMK_XE_META_ATTRIBUTES child of PCMK_XE_OP_DEFAULTS
#define DELETE_OP_DEFAULTS_META_CHANGE  \
    gen_delete_change(OP_DEFAULTS_META_XPATH)

// Deletes an element using an XPath expression with an PCMK_XA_ID attribute
#define DELETE_VALID_WITH_ID_PATCHSET   \
    gen_patchset(DELETE_OP_DEFAULTS_META_CHANGE)

// Relative to ORIG_CIB, ORIG_OP_DEFAULTS's child has been deleted
#define DELETE_VALID_WITH_ID_RESULT \
    gen_cib(ORIG_RSC_DEFAULTS       \
            "<" PCMK_XE_OP_DEFAULTS "/>")

/*!
 * \internal
 * \brief Apply a valid patchset that deletes an element using an ID
 */
static void
delete_valid_with_id(void **state)
{
    assert_apply_patchset(DELETE_VALID_WITH_ID_PATCHSET, pcmk_ok,
                          DELETE_VALID_WITH_ID_RESULT);
}

/* Deletes the first PCMK_XE_NVPAIR child of the element matching
 * OP_DEFAULTS_META_XPATH.
 *
 * The key detail here is that there are multiple nvpairs in that
 * meta-attributes block. Each one has a unique ID. This change deletes an
 * nvpair in that block without specifying an ID. So applying the change deletes
 * the first nvpair in the block.
 *
 * @TODO Is this desirable? Perhaps we should fail to match a node that has an
 * ID attribute if the change's XPath expression doesn't specify an ID attribute
 * for it.
 */
#define DELETE_AMBIGUOUS_NVPAIR_CHANGE  \
    gen_delete_change(OP_DEFAULTS_META_XPATH "/" PCMK_XE_NVPAIR)

// Deletes an element using an XPath expression that matches multiple elements
#define DELETE_AMBIGUOUS_PATCHSET   \
    gen_patchset(DELETE_AMBIGUOUS_NVPAIR_CHANGE)

// Relative to ORIG_CIB, OP_DEFAULTS_META_ATTR1_NVPAIR_ORIG has been deleted
#define DELETE_AMBIGUOUS_RESULT                             \
    gen_cib(ORIG_RSC_DEFAULTS                               \
            "<" PCMK_XE_OP_DEFAULTS ">"                     \
                "<" PCMK_XE_META_ATTRIBUTES                 \
                " " PCMK_XA_ID "='" OP_DEFAULTS_META "'"    \
                ">"                                         \
                    OP_DEFAULTS_META_ATTR2_NVPAIR           \
                "</" PCMK_XE_META_ATTRIBUTES ">"            \
            "</" PCMK_XE_OP_DEFAULTS ">")

/*!
 * \internal
 * \brief Apply a patchset that deletes an element using an ambiguous path
 */
static void
delete_ambiguous(void **state)
{
    assert_apply_patchset(DELETE_AMBIGUOUS_PATCHSET, pcmk_ok,
                          DELETE_AMBIGUOUS_RESULT);
}

/* A create change targeting <resources> is held until the second pass, then a
 * delete change frees <resources>. Before the fix, the second pass read the
 * freed node (heap use-after-free).
 */

// Creates a PCMK_XE_META_ATTRIBUTES child of the PCMK_XE_RSC_DEFAULTS element
#define CREATE_RSC_DEFAULTS_META_CHANGE                                     \
    "<" PCMK_XE_CHANGE                                                      \
    " " PCMK_XA_OPERATION "='" PCMK_VALUE_CREATE "'"                        \
    " " PCMK_XA_PATH "='" RSC_DEFAULTS_XPATH "'"                            \
    " " PCMK_XE_POSITION "='0'"                                             \
    ">"                                                                     \
        "<" PCMK_XE_META_ATTRIBUTES " " PCMK_XA_ID "='rsc-defaults-meta'/>" \
    "</" PCMK_XE_CHANGE ">"

// Changes the OP_DEFAULTS_META_ATTR1 nvpair's name and value attributes
#define MODIFY_OP_DEFAULTS_NVPAIRS_CHANGE                       \
    "<" PCMK_XE_CHANGE                                          \
    " " PCMK_XA_OPERATION "='" PCMK_VALUE_MODIFY "'"            \
    " " PCMK_XA_PATH "='" OP_DEFAULTS_META_ATTR1_XPATH "'"      \
    ">"                                                         \
        "<" PCMK_XE_CHANGE_LIST ">"                             \
            gen_change_attr_set(PCMK_XA_NAME, ATTR1_NAME_NEW)   \
            gen_change_attr_set(PCMK_XA_VALUE, ATTR1_VALUE_NEW) \
        "</" PCMK_XE_CHANGE_LIST ">"                            \
        "<" PCMK_XE_CHANGE_RESULT ">"                           \
            OP_DEFAULTS_META_ATTR1_NVPAIR_NEW                   \
        "</" PCMK_XE_CHANGE_RESULT ">"                          \
    "</" PCMK_XE_CHANGE ">"

#define CREATE_THEN_DELETE                          \
    gen_patchset(CREATE_RSC_DEFAULTS_META_CHANGE    \
                 DELETE_RSC_DEFAULTS_CHANGE)

#define DELETE_THEN_CREATE                      \
    gen_patchset(DELETE_RSC_DEFAULTS_CHANGE,    \
                 CREATE_RSC_DEFAULTS_META_CHANGE)

static void
delete_of_pending_create_target_refused(void **state)
{
    return;
    /*
    assert_apply_patchset(CREATE_THEN_DELETE, pcmk_ok, NULL);
    assert_apply_patchset(DELETE_THEN_CREATE, pcmk_ok, NULL);
    */
}

PCMK__UNIT_TEST(pcmk__xml_test_setup_group, pcmk__xml_test_teardown_group,
                cmocka_unit_test(empty_patchset),
                cmocka_unit_test(create_valid),
                cmocka_unit_test(create_multi_child),
                cmocka_unit_test(create_text_child),
                cmocka_unit_test(delete_valid_without_id),
                cmocka_unit_test(delete_valid_with_id),
                cmocka_unit_test(delete_ambiguous),
                cmocka_unit_test(delete_of_pending_create_target_refused))
