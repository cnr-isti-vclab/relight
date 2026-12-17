#include "imageview.h"
#include "relightapp.h"
#include "../src/project.h"

#include <QGraphicsPixmapItem>
#include <QVBoxLayout>
#include <QMessageBox>
#include <QToolBar>
#include <QLabel>
#include <QFileInfo>


ImageView::ImageView(QWidget *parent): Canvas(parent) {
	setScene(&scene);
	imagePixmap = new QGraphicsPixmapItem();
	imagePixmap->setZValue(-1);
	scene.addItem(imagePixmap);

}

void ImageView::clear() {
	//remove all elements from scene.
	//scene.clear();
	QPixmap p;
	imagePixmap->setPixmap(p);
	emit imageShown(-1);
}

void ImageView::showImage(int id) {
	Project &project = qRelightApp->project();
	if(project.images.size() <= size_t(id))
		return;

	QImage img = project.readImage(id);
	if(img.isNull()) {
		QMessageBox::critical(this, "Houston we have a problem!", "Could not load image " + project.images[id].filename);
		return;
	}
	imagePixmap->setPixmap(QPixmap::fromImage(img));
	setSceneRect(scene.itemsBoundingRect());

	current_image = id;
	emit imageShown(id);
}

void ImageView::setSkipped(int image) {
	if(image != current_image)
		return;
}



void ImageView::fit() {
	if(imagePixmap)
		fitInView(scene.itemsBoundingRect(), Qt::KeepAspectRatio);
				  //imagePixmap->boundingRect());
}

void ImageView::one() {
	double current_scale = transform().m11();
	double s = 1/current_scale;
	scale(s, s);
}

void ImageView::next() {
	const size_t count = qRelightApp->project().images.size();
	if(count == 0)
		return;
	const size_t next_image = current_image < 0
		? 0
		: (size_t(current_image) + 1) % count;
	showImage(int(next_image));
}

void ImageView::prev() {
	const size_t count = qRelightApp->project().images.size();
	if(count == 0)
		return;
	const size_t previous_image = current_image <= 0 || size_t(current_image) >= count
		? count - 1
		: size_t(current_image - 1);
	showImage(int(previous_image));
}


ImageViewer::ImageViewer(QWidget *parent): QFrame(parent) {
	QVBoxLayout *layout = new QVBoxLayout(this);
	
	layout->addWidget(toolbar = new QToolBar(), 0, Qt::AlignCenter);
	layout->addWidget(view = new ImageView());
	layout->addWidget(imageInfo = new QLabel());
	imageInfo->setAlignment(Qt::AlignCenter);
	connect(view, &ImageView::imageShown, this, [this](int id) {
		Project &project = qRelightApp->project();
		if(id < 0 || size_t(id) >= project.images.size()) {
			imageInfo->clear();
			return;
		}
		imageInfo->setText(QString("%1 - %2").arg(id + 1).arg(QFileInfo(project.images[id].filename).fileName()));
	});

	QAction *fit = qRelightApp->action("zoom_fit");
	toolbar->addAction(fit->icon(), fit->text(), view, SLOT(fit()));

	QAction *one = qRelightApp->action("zoom_one");
	toolbar->addAction(one->icon(), one->text(), view, SLOT(one()));

	QAction *in = qRelightApp->action("zoom_in");
	toolbar->addAction(in->icon(), in->text(), view, SLOT(zoomIn()));

	QAction *out = qRelightApp->action("zoom_out");
	toolbar->addAction(out->icon(), out->text(), view, SLOT(zoomOut()));

	QAction *prev = qRelightApp->action("previous_image");
	toolbar->addAction(prev->icon(), prev->text(), view, SLOT(prev()));

	QAction *next = qRelightApp->action("next_image");
	toolbar->addAction(next->icon(), next->text(), view, SLOT(next()));
}

void ImageViewer::showImage(int id) {
	view->showImage(id);
}

