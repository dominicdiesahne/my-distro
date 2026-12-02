/*
 * my-reader-list (1.10.0): the screen reader's list of a page's headings or
 * links (Ctrl+Shift+F7 in Chromium) on the screen, for those who see it
 * too. my-reader (panel/my-reader.c) has no toolkit; it starts this when
 * the list opens and closes it with the list (see "A list of the page's
 * headings or links" there). Not to be started by hand.
 *
 * A small window that never takes the keyboard: the list's keys (Up, Down,
 * Home, End, Left, Right, Enter, Escape) are the reader's while the list is
 * open, the others stay Chromium's, whose page the list goes into. It shows
 * the entries and follows the one the reader picked; with the mouse a click
 * picks an entry (the reader says it), a double click or "Go there" goes
 * there like Enter, "Close" (or the window's close button) closes the list
 * like Escape. It is not on the accessibility bus (NO_AT_BRIDGE): the reader
 * says the entries itself, and would say them twice.
 *
 * It talks with the reader over its stdin and stdout (a socket), a line
 * each, a tab between the words:
 *   from the reader   "title\tTEXT" (a new list, empty: its title),
 *                     "item\tTEXT" (an entry), "show\tN" (the list is
 *                     complete: shown, entry N picked), "select\tN"
 *   to the reader     "select\tN" (a click), "go\tN", "close"
 * It ends when its input does (the reader closed the list, or is gone).
 */
#include <gtk/gtk.h>
#include <unistd.h>

#include "i18n.h"

static GtkWidget *win, *view;
static GtkListStore *store;
static GtkTreeSelection *sel;
static int quiet;                    /* selecting for the reader: not told back */
static int filling;                  /* between "title" and "show" */
static int shown = -1;               /* the entry the reader has picked */
static GString *input;

/* To the reader: "WORD" or "WORD<tab>N" (N >= 0) */
static void tell(const char *word, int n)
{
	if (n >= 0)
		printf("%s\t%d\n", word, n);
	else
		printf("%s\n", word);
	fflush(stdout);
}

/* The entry picked, or -1 */
static int picked(void)
{
	GtkTreeModel *m;
	GtkTreeIter it;
	GtkTreePath *p;
	int n;

	if (!gtk_tree_selection_get_selected(sel, &m, &it))
		return -1;
	p = gtk_tree_model_get_path(m, &it);
	n = gtk_tree_path_get_indices(p)[0];
	gtk_tree_path_free(p);
	return n;
}

/* Entry N is picked (for the reader), and shown */
static void pick(int n)
{
	int rows = gtk_tree_model_iter_n_children(GTK_TREE_MODEL(store), NULL);
	GtkTreePath *p;

	if (n < 0 || n >= rows)
		return;
	shown = n;
	quiet++;
	p = gtk_tree_path_new_from_indices(n, -1);
	gtk_tree_view_set_cursor(GTK_TREE_VIEW(view), p, NULL, FALSE);
	gtk_tree_selection_select_path(sel, p);
	gtk_tree_view_scroll_to_cell(GTK_TREE_VIEW(view), p, NULL, FALSE, 0, 0);
	gtk_tree_path_free(p);
	quiet--;
}

static void on_changed(GtkTreeSelection *s, gpointer d)
{
	int n;

	(void)s; (void)d;
	/* (only a click: GTK picks the first row by itself at times, while
	 * drawing a list without a pick, which the reader mustn't hear of) */
	if (!quiet && !filling && (n = picked()) >= 0 && n != shown) {
		shown = n;
		tell("select", n);
	}
}

static void on_activated(GtkTreeView *v, GtkTreePath *p, GtkTreeViewColumn *c, gpointer d)
{
	(void)v; (void)c; (void)d;
	tell("go", gtk_tree_path_get_indices(p)[0]);
}

static void on_go(GtkButton *b, gpointer d)
{
	int n = picked();

	(void)b; (void)d;
	if (n >= 0)
		tell("go", n);
}

static void on_close(GtkButton *b, gpointer d)
{
	(void)b; (void)d;
	tell("close", -1);
}

static gboolean on_delete(GtkWidget *w, GdkEvent *e, gpointer d)
{
	(void)w; (void)e; (void)d;
	tell("close", -1);            /* (the reader ends it) */
	return TRUE;
}

/* (should it get the keyboard after all: the reader's keys) */
static gboolean on_key(GtkWidget *w, GdkEventKey *e, gpointer d)
{
	(void)w; (void)d;
	if (e->keyval == GDK_KEY_Escape) {
		tell("close", -1);
		return TRUE;
	}
	return FALSE;                 /* (Enter: row-activated) */
}

/* A line from the reader */
static void command(char *line)
{
	char *tab = strchr(line, '\t'), *arg = tab ? tab + 1 : (char *)"";

	if (tab)
		*tab = '\0';
	if (!strcmp(line, "title")) {
		filling = 1;
		shown = -1;
		gtk_list_store_clear(store);
		gtk_window_set_title(GTK_WINDOW(win), arg);
	} else if (!strcmp(line, "item")) {
		gtk_list_store_insert_with_values(store, NULL, -1, 0, arg, -1);
	} else if (!strcmp(line, "show")) {
		if (!gtk_widget_get_visible(win))
			gtk_widget_show_all(win);
		pick(atoi(arg));
		filling = 0;
	} else if (!strcmp(line, "select")) {
		pick(atoi(arg));
	}
	/* (a test can see what it shows: MY_READER_LIST_LOG=FILE) */
	if (getenv("MY_READER_LIST_LOG") && (!strcmp(line, "show") || !strcmp(line, "select"))) {
		FILE *log = fopen(getenv("MY_READER_LIST_LOG"), "a");
		int n = picked();
		GtkTreeIter it;
		char *text = NULL;

		if (log) {
			if (n >= 0 && gtk_tree_model_iter_nth_child(GTK_TREE_MODEL(store), &it, NULL, n))
				gtk_tree_model_get(GTK_TREE_MODEL(store), &it, 0, &text, -1);
			fprintf(log, "%s: %s, %d rows, row %d: %s\n", line, gtk_window_get_title(GTK_WINDOW(win)),
			        gtk_tree_model_iter_n_children(GTK_TREE_MODEL(store), NULL), n + 1,
			        text ? text : "");
			g_free(text);
			fclose(log);
		}
	}
}

static gboolean on_input(GIOChannel *ch, GIOCondition c, gpointer d)
{
	char buf[4096], *nl;
	ssize_t n;

	(void)ch; (void)c; (void)d;
	n = read(0, buf, sizeof buf);
	if (n <= 0) {
		gtk_main_quit();          /* (the reader closed the list) */
		return G_SOURCE_REMOVE;
	}
	g_string_append_len(input, buf, n);
	while ((nl = memchr(input->str, '\n', input->len))) {
		char *line = g_strndup(input->str, nl - input->str);

		g_string_erase(input, 0, nl - input->str + 1);
		if (g_utf8_validate(line, -1, NULL))
			command(line);
		g_free(line);
	}
	return G_SOURCE_CONTINUE;
}

int main(int argc, char **argv)
{
	GtkWidget *box, *scroll, *buttons, *go, *shut;
	GtkCellRenderer *cell;
	GIOChannel *ch;

	i18n_init();
	setenv("NO_AT_BRIDGE", "1", 1);   /* (the reader says the entries itself) */
	gtk_init(&argc, &argv);
	input = g_string_new(NULL);

	win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
	/* never the keyboard: it stays in Chromium, the reader has the list's keys */
	gtk_window_set_accept_focus(GTK_WINDOW(win), FALSE);
	gtk_window_set_focus_on_map(GTK_WINDOW(win), FALSE);
	gtk_window_set_keep_above(GTK_WINDOW(win), TRUE);
	gtk_window_set_skip_taskbar_hint(GTK_WINDOW(win), TRUE);
	gtk_window_set_skip_pager_hint(GTK_WINDOW(win), TRUE);
	gtk_window_set_type_hint(GTK_WINDOW(win), GDK_WINDOW_TYPE_HINT_UTILITY);
	gtk_window_set_default_size(GTK_WINDOW(win), 440, 380);
	gtk_window_set_position(GTK_WINDOW(win), GTK_WIN_POS_CENTER);
	gtk_window_set_icon_name(GTK_WINDOW(win), "view-list");
	g_signal_connect(win, "delete-event", G_CALLBACK(on_delete), NULL);
	g_signal_connect(win, "key-press-event", G_CALLBACK(on_key), NULL);

	box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	gtk_container_set_border_width(GTK_CONTAINER(box), 8);
	gtk_container_add(GTK_CONTAINER(win), box);

	store = gtk_list_store_new(1, G_TYPE_STRING);
	view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(store));
	gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(view), FALSE);
	gtk_tree_view_set_enable_search(GTK_TREE_VIEW(view), FALSE);
	cell = gtk_cell_renderer_text_new();
	g_object_set(cell, "ellipsize", PANGO_ELLIPSIZE_END, NULL);
	gtk_tree_view_insert_column_with_attributes(GTK_TREE_VIEW(view), -1, NULL, cell, "text", 0, NULL);
	sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(view));
	gtk_tree_selection_set_mode(sel, GTK_SELECTION_SINGLE);
	g_signal_connect(sel, "changed", G_CALLBACK(on_changed), NULL);
	g_signal_connect(view, "row-activated", G_CALLBACK(on_activated), NULL);
	scroll = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(scroll), GTK_SHADOW_IN);
	gtk_container_add(GTK_CONTAINER(scroll), view);
	gtk_box_pack_start(GTK_BOX(box), scroll, TRUE, TRUE, 0);

	buttons = gtk_button_box_new(GTK_ORIENTATION_HORIZONTAL);
	gtk_button_box_set_layout(GTK_BUTTON_BOX(buttons), GTK_BUTTONBOX_END);
	gtk_box_set_spacing(GTK_BOX(buttons), 8);
	go = gtk_button_new_with_label(_("Go there"));
	shut = gtk_button_new_with_label(_("Close"));
	g_signal_connect(go, "clicked", G_CALLBACK(on_go), NULL);
	g_signal_connect(shut, "clicked", G_CALLBACK(on_close), NULL);
	gtk_container_add(GTK_CONTAINER(buttons), go);
	gtk_container_add(GTK_CONTAINER(buttons), shut);
	gtk_box_pack_start(GTK_BOX(box), buttons, FALSE, FALSE, 0);

	ch = g_io_channel_unix_new(0);
	g_io_add_watch(ch, G_IO_IN | G_IO_HUP | G_IO_ERR, on_input, NULL);
	g_io_channel_unref(ch);
	gtk_main();
	return 0;
}
