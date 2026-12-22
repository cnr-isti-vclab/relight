#include "markerdialog.h"
#include "spherepicking.h"
#include "alignpicking.h"
#include "imageview.h"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QDialogButtonBox>
#include <QLabel>
#include <QPushButton>
#include "../src/align/align.h"

MarkerDialog::MarkerDialog(Marker marker, QWidget *parent): QDialog(parent) {

	QVBoxLayout *content = new QVBoxLayout(this);

	setModal(true);
	switch(marker) {
		case SPHERE:
			sphere_status = new QLabel("Select at least 5 points on the sphere boundary.");
			sphere_picking = new SpherePicking();
			content->addWidget(sphere_picking);

			break;
		case ALIGN:
			align_picking = new AlignPicking();
			content->addWidget(align_picking);
			break;
	}

	button_box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);

	connect(button_box, SIGNAL(accepted()), this, SLOT(accept()));
	connect(button_box, SIGNAL(rejected()), this, SLOT(reject()));

	QHBoxLayout *footer = new QHBoxLayout;
	if(sphere_status) {
		footer->addWidget(sphere_status);
		footer->addStretch();
	}
	footer->addWidget(button_box);
	content->addLayout(footer);
	if(sphere_picking) {
		button_box->button(QDialogButtonBox::Ok)->setEnabled(false);
		connect(sphere_picking, &SpherePicking::borderPointsChanged,
				this, &MarkerDialog::onSphereBorderPointsChanged);
	}
	showMaximized();
}


void MarkerDialog::setAlign(Align *align) {
	QRectF region;
	if(!align->regions.empty())
		region = align->regions.front();
	align_picking->setAlign(region);
}

QRectF MarkerDialog::getAlign() {
	return align_picking->getRect();

}
void MarkerDialog::setSphere(Sphere *sphere) {
	sphere_picking->setSphere(sphere);
}

void MarkerDialog::onSphereBorderPointsChanged(int count) {
	button_box->button(QDialogButtonBox::Ok)->setEnabled(count >= 5);
	if(count < 5)
		sphere_status->setText(QString("Select at least 5 points on the sphere boundary — %1 selected.").arg(count));
	else
		sphere_status->setText(QString("%1 boundary points selected.").arg(count));
}

void  MarkerDialog::clear() {
	if(align_picking) {
		align_picking->clear();
	}
	if(sphere_picking)
		sphere_picking->clear();

}

void MarkerDialog::accept() {
	QDialog::accept();
}

void MarkerDialog::reject() {
	QDialog::reject();
}
